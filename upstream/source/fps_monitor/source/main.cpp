/* PS5 volume bridge host payload.
 *
 * Keeps the ShellUI controller watcher loaded across ShellUI restarts and
 * rest mode, and runs the WiiM HTTPS worker that receives its UDP events.
 * Derived from fps-monitor-panel's host bootstrap (OnionHEN /
 * LightningMods, GPL-3.0-or-later).
 */
#include "home_tile.hpp"
#include "net_bridge.hpp"
#include "runtime_status.hpp"
#include "settings_server.hpp"
#include "toolbox_injection.hpp"
#include "version.hpp"

#include <onion/elfldr.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/proc_query.h>
#include <onion/ready.h>

#include <ps5/kernel.h>
#include <ps5/payload.h>

#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

extern "C" {
#include <ps5/payload.h>

bool Inject_Toolbox(int pid, uint8_t *elf);
extern uint8_t vol_shellui_elf_start[];

int sceKernelGetProcessName(int pid, char *name);
int sceKernelSendNotificationRequest(int32_t device, void *req, size_t size,
                                     int32_t blocking);
}

uintptr_t kernel_base = 0;

namespace {

constexpr const char *kLogDir = "/data/ps5vol";
constexpr const char *kLogPath = "/data/ps5vol/volbridge.log";
constexpr const char *kCrashLogPath = "/data/ps5vol/crash.log";
constexpr const char *kHostMarker = "ps5vol2";
constexpr const char *kShellUiMarker = "ps5vol_ui2";
constexpr const char *kShellUiReadySprx[] = {
    "libSceNpTrophy.sprx",
    "libSceNpTrophy2.sprx",
};
constexpr int kSprxPollMax = 60;
constexpr useconds_t kSprxPollUs = 500 * 1000;
constexpr int kInjectTimeoutMs = 45 * 1000;
constexpr int kInjectPollMs = 250;
constexpr int kInjectMaxFailures = 3;
/* Do not inject into a ShellUI that is still booting (same guard as
 * fps-monitor-panel, which saw early boot injection hang Mono). */
constexpr time_t kBootSettleSec = 120;
constexpr time_t kShellUiSettleSec = 10;
constexpr time_t kCrashWindowSec = 120;
constexpr int kMaxShellUiCrashes = 3;

const char *fault_name(int sig) {
  switch (sig) {
  case SIGSEGV:
    return "SIGSEGV";
  case SIGBUS:
    return "SIGBUS";
  case SIGILL:
    return "SIGILL";
  case SIGFPE:
    return "SIGFPE";
  case SIGABRT:
    return "SIGABRT";
  case SIGSYS:
    return "SIGSYS";
  default:
    return "?";
  }
}

void on_fault(int sig, siginfo_t *info, void *ctx) {
  long tid = -1;
  (void)syscall(SYS_thr_self, &tid);
  const ucontext_t *uc = static_cast<const ucontext_t *>(ctx);
  LOG_ERROR("ps5vol: CRASH %s (%d) code=%d addr=%p rip=%#lx rsp=%#lx tid=%ld",
            fault_name(sig), sig, info ? info->si_code : 0,
            info ? info->si_addr : nullptr,
            uc ? (unsigned long)uc->uc_mcontext.mc_rip : 0UL,
            uc ? (unsigned long)uc->uc_mcontext.mc_rsp : 0UL, tid);
  raise(sig);
}

void install_crash_handler() {
  static char alt_stack[64 * 1024];
  stack_t ss {};
  ss.ss_sp = alt_stack;
  ss.ss_size = sizeof(alt_stack);
  if (sigaltstack(&ss, nullptr) != 0)
    LOG_WARN("ps5vol: sigaltstack failed errno=%d", errno);
  struct sigaction sa {};
  sa.sa_sigaction = on_fault;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
  sigemptyset(&sa.sa_mask);
  for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS})
    if (sigaction(sig, &sa, nullptr) != 0)
      LOG_WARN("ps5vol: sigaction(%s) failed errno=%d", fault_name(sig), errno);
}

const char *inject_result_name(onion::ToolboxInjectionResult r) {
  switch (r) {
  case onion::ToolboxInjectionResult::AlreadyReady:
    return "AlreadyReady";
  case onion::ToolboxInjectionResult::Injected:
    return "Injected";
  case onion::ToolboxInjectionResult::TargetNotFound:
    return "TargetNotFound";
  case onion::ToolboxInjectionResult::InjectFailed:
    return "InjectFailed";
  case onion::ToolboxInjectionResult::ReadyTimeout:
    return "ReadyTimeout";
  case onion::ToolboxInjectionResult::TargetChanged:
    return "TargetChanged";
  case onion::ToolboxInjectionResult::TargetDied:
    return "TargetDied";
  }
  return "?";
}

bool alive_marker(const char *name) {
  pid_t pid = -1;
  return onion_ready_read_pid(name, &pid) && pid > 1 && pid != getpid() &&
         onion_proc_is_alive(pid);
}

bool sprx_loaded(pid_t pid, const char *name) {
  uint32_t handle = static_cast<uint32_t>(-1);
  return kernel_dynlib_handle(pid, name, &handle) == 0 &&
         handle != static_cast<uint32_t>(-1);
}

bool wait_shellui_ready(pid_t pid) {
  static pid_t warned_pid = -1;
  for (const char *name : kShellUiReadySprx) {
    int i = 0;
    for (; i < kSprxPollMax && !sprx_loaded(pid, name); ++i) {
      if (!onion_proc_is_alive(pid)) {
        LOG_DEBUG("ps5vol: SceShellUI pid=%d exited while waiting", (int)pid);
        return false;
      }
      usleep(kSprxPollUs);
    }
    if (i == kSprxPollMax) {
      if (warned_pid != pid)
        LOG_WARN("ps5vol: %s missing in SceShellUI pid=%d", name, (int)pid);
      warned_pid = pid;
      return false;
    }
  }
  return true;
}

void ensure_watcher(onion::ToolboxInject &injector) {
  const pid_t pid = onion_find_pid("SceShellUI");
  timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  static pid_t last_pid = -1;
  static time_t last_inject_at = 0;
  static int crash_streak = 0;
  static bool gave_up = false;
  if (pid != last_pid) {
    if (last_pid > 1) {
      const bool ours = last_inject_at != 0 &&
                        ts.tv_sec - last_inject_at <= kCrashWindowSec;
      crash_streak = ours ? crash_streak + 1 : 0;
      LOG_WARN("ps5vol: SceShellUI pid=%d gone%s", (int)last_pid,
               ours ? " within crash window of injection" : "");
      if (ours && crash_streak >= kMaxShellUiCrashes && !gave_up) {
        gave_up = true;
        LOG_ERROR("ps5vol: SceShellUI died %d times after injection; stopping "
                  "injection for this session",
                  crash_streak);
      }
    }
    last_pid = pid;
  }
  if (gave_up || pid <= 1 || injector.is_ready_for(pid))
    return;

  static pid_t seen_pid = -1;
  static time_t seen_at = 0;
  if (pid != seen_pid) {
    seen_pid = pid;
    seen_at = ts.tv_sec;
  }
  if (ts.tv_sec < kBootSettleSec || ts.tv_sec - seen_at < kShellUiSettleSec)
    return;

  static pid_t failed_pid = -1;
  static int failures = 0;
  if (pid == failed_pid && failures >= kInjectMaxFailures)
    return;
  if (!wait_shellui_ready(pid))
    return;

  LOG_INFO("ps5vol: injecting watcher into SceShellUI pid=%d", (int)pid);
  last_inject_at = ts.tv_sec ? ts.tv_sec : 1;
  const onion::ToolboxInjectionOutcome outcome = injector.inject(
      []() -> pid_t { return onion_find_pid("SceShellUI"); },
      [](pid_t target) -> bool {
        return Inject_Toolbox(static_cast<int>(target), vol_shellui_elf_start);
      },
      kInjectTimeoutMs, kInjectPollMs, pid);
  if (outcome.ready()) {
    LOG_INFO("ps5vol: watcher online pid=%d", (int)outcome.pid);
    failed_pid = -1;
    return;
  }
  LOG_ERROR("ps5vol: watcher inject failed pid=%d result=%s", (int)outcome.pid,
            inject_result_name(outcome.result));
  if (outcome.pid != failed_pid) {
    failed_pid = outcome.pid;
    failures = 0;
  }
  if (++failures == kInjectMaxFailures)
    LOG_WARN("ps5vol: giving up on SceShellUI pid=%d until it restarts",
             (int)outcome.pid);
}

bool watcher_online() {
  const pid_t shell_pid = onion_find_pid("SceShellUI");
  pid_t watcher_pid = -1;
  return shell_pid > 1 &&
         onion_ready_read_pid(kShellUiMarker, &watcher_pid) &&
         watcher_pid == shell_pid && onion_proc_is_alive(watcher_pid);
}

/* One toast per host run, only once both the controller watcher is attached
 * and the WiiM worker has a live connection. This is what the user sees after
 * the ~2 minute post-boot settle wait. */
void maybe_notify_ready() {
  static bool notified = false;
  if (notified)
    return;
  NetBridgeState state {};
  net_bridge_get_state(&state);
  if (state.wiim_ip[0] == 0 || !state.synced)
    return;
  if (!watcher_online())
    return;
  onion_notify(0, "[PS5 Volume Bridge] Ready - volume controls are active.");
  LOG_INFO("ps5vol: ready notification sent (watcher online, WiiM synced)");
  notified = true;
}

} // namespace

namespace ps5vol {

bool watcher_online_runtime() { return ::watcher_online(); }

} // namespace ps5vol

int main() {
  (void)syscall(SYS_thr_set_name, -1, "ps5vol.elf");
  payload_args_t *args = payload_get_args();
  if (args)
    kernel_base = args->kdata_base_addr;
  const int priv_rc = elfldr_raise_privileges(getpid());

  const int mkdir_errno = mkdir(kLogDir, 0777) == 0 ? 0 : errno;
  onion_log_configure("PS5Vol", kLogPath);
  onion_log_configure_crash(kCrashLogPath);
  onion_notify_set_send(
      reinterpret_cast<onion_notify_send_fn>(sceKernelSendNotificationRequest));
  install_crash_handler();
  if (!args)
    LOG_ERROR("ps5vol: no payload args; kernel_base unknown");
  if (priv_rc != 0)
    LOG_ERROR("ps5vol: raising privileges failed rc=%d", priv_rc);
  if (mkdir_errno != 0 && mkdir_errno != EEXIST)
    LOG_ERROR("ps5vol: mkdir %s failed errno=%d", kLogDir, mkdir_errno);

  if (alive_marker(kHostMarker)) {
    LOG_WARN("ps5vol: already running; exiting");
    return 0;
  }
  (void)onion_ready_signal_pid(kHostMarker, getpid());

  if (net_bridge_start() != 0)
    LOG_ERROR("ps5vol: network worker did not start");
  if (settings_server_start() != 0)
    LOG_ERROR("ps5vol: settings server did not start");
  home_tile_start(kBootSettleSec);
  LOG_INFO("ps5vol: started pid=%d uid=%d version=%s", (int)getpid(),
           (int)getuid(), ps5vol::kVersion);

  onion::ToolboxInject injector(kShellUiMarker);
  while (true) {
    ensure_watcher(injector);
    maybe_notify_ready();
    sleep(1);
  }
}
