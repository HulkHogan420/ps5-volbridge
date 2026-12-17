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

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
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

/* Async-signal-safe formatting helpers for the crash handler. */
void crash_put(char *buf, size_t &len, size_t cap, const char *s) {
  while (*s && len + 1 < cap)
    buf[len++] = *s++;
}

void crash_put_uint(char *buf, size_t &len, size_t cap, unsigned long v,
                    int base) {
  char tmp[32];
  size_t n = 0;
  do {
    const unsigned digit = (unsigned)(v % (unsigned long)base);
    tmp[n++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
    v /= (unsigned long)base;
  } while (v && n < sizeof(tmp));
  while (n > 0 && len + 1 < cap)
    buf[len++] = tmp[--n];
}

void crash_put_int(char *buf, size_t &len, size_t cap, long v) {
  if (v < 0) {
    crash_put(buf, len, cap, "-");
    crash_put_uint(buf, len, cap, (unsigned long)(-(v + 1)) + 1UL, 10);
  } else {
    crash_put_uint(buf, len, cap, (unsigned long)v, 10);
  }
}

void on_fault(int sig, siginfo_t *info, void *ctx) {
  long tid = -1;
  (void)syscall(SYS_thr_self, &tid);
  const ucontext_t *uc = static_cast<const ucontext_t *>(ctx);
  char buf[512];
  size_t len = 0;
  crash_put(buf, len, sizeof(buf), "ps5vol: CRASH ");
  crash_put(buf, len, sizeof(buf), fault_name(sig));
  crash_put(buf, len, sizeof(buf), " (");
  crash_put_int(buf, len, sizeof(buf), sig);
  crash_put(buf, len, sizeof(buf), ") code=");
  crash_put_int(buf, len, sizeof(buf), info ? info->si_code : 0);
  crash_put(buf, len, sizeof(buf), " addr=0x");
  crash_put_uint(buf, len, sizeof(buf),
                 (unsigned long)(info ? info->si_addr : nullptr), 16);
  crash_put(buf, len, sizeof(buf), " rip=0x");
  crash_put_uint(buf, len, sizeof(buf),
                 uc ? (unsigned long)uc->uc_mcontext.mc_rip : 0UL, 16);
  crash_put(buf, len, sizeof(buf), " rsp=0x");
  crash_put_uint(buf, len, sizeof(buf),
                 uc ? (unsigned long)uc->uc_mcontext.mc_rsp : 0UL, 16);
  crash_put(buf, len, sizeof(buf), " tid=");
  crash_put_int(buf, len, sizeof(buf), tid);
  crash_put(buf, len, sizeof(buf), "\n");
  const int fd = open(kCrashLogPath, O_WRONLY | O_CREAT | O_APPEND, 0666);
  if (fd >= 0) {
    const ssize_t ignored = write(fd, buf, len);
    (void)ignored;
    close(fd);
  } else {
    const ssize_t ignored = write(2, buf, len);
    (void)ignored;
  }
  signal(sig, SIG_DFL);
  raise(sig);
}

void install_crash_handler() {
  static char alt_stack[64 * 1024];
  stack_t ss{};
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

bool alive_marker(const char *name, const char *expected_proc) {
  pid_t pid = -1;
  if (!onion_ready_read_pid(name, &pid) || pid <= 1 || pid == getpid() ||
      !onion_proc_is_alive(pid))
    return false;
  char proc_name[64] = {};
  if (sceKernelGetProcessName((int)pid, proc_name) >= 0)
    return strcmp(proc_name, expected_proc) == 0;
  return true;
}

std::atomic<int> g_inject_failures{0};
std::atomic<bool> g_inject_gave_up{false};

/* RuntimeStatus snapshot cached by the main loop so settings requests only
 * do atomic loads instead of process/marker checks. */
std::atomic<int> g_cached_shell_pid{0};
std::atomic<int> g_cached_watcher_pid{0};
std::atomic<bool> g_cached_watcher_online{false};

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
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  static pid_t last_pid = -1;
  static time_t last_inject_at = 0;
  static int crash_streak = 0;
  static bool gave_up = false;
  if (pid != last_pid) {
    if (last_pid > 1) {
      const bool ours =
          last_inject_at != 0 && ts.tv_sec - last_inject_at <= kCrashWindowSec;
      crash_streak = ours ? crash_streak + 1 : 0;
      LOG_WARN("ps5vol: SceShellUI pid=%d gone%s", (int)last_pid,
               ours ? " within crash window of injection" : "");
      if (ours && crash_streak >= kMaxShellUiCrashes && !gave_up) {
        gave_up = true;
        g_inject_gave_up.store(true);
        LOG_ERROR("ps5vol: SceShellUI died %d times after injection; stopping "
                  "injection for this session",
                  crash_streak);
      }
    }
    last_pid = pid;
  }
  if (gave_up || pid <= 1 || injector.is_ready_for(pid)) return;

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
  if (pid == failed_pid && failures >= kInjectMaxFailures) return;
  if (!wait_shellui_ready(pid)) return;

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
    failures = 0;
    g_inject_failures.store(0);
    return;
  }
  LOG_ERROR("ps5vol: watcher inject failed pid=%d result=%s", (int)outcome.pid,
            inject_result_name(outcome.result));
  if (outcome.pid != failed_pid) {
    failed_pid = outcome.pid;
    failures = 0;
  }
  ++failures;
  g_inject_failures.store(failures);
  if (failures == kInjectMaxFailures)
    LOG_WARN("ps5vol: giving up on SceShellUI pid=%d until it restarts",
             (int)outcome.pid);
}

bool watcher_online() {
  const pid_t shell_pid = onion_find_pid("SceShellUI");
  pid_t watcher_pid = -1;
  return shell_pid > 1 && onion_ready_read_pid(kShellUiMarker, &watcher_pid) &&
         watcher_pid == shell_pid && onion_proc_is_alive(watcher_pid);
}

/* One toast per host run, only once both the controller watcher is attached
 * and the WiiM worker has a live connection. This is what the user sees after
 * the ~2 minute post-boot settle wait. */
void maybe_notify_ready() {
  static bool notified = false;
  if (notified) return;
  NetBridgeState state{};
  net_bridge_get_state(&state);
  if (state.wiim_ip[0] == 0 || !state.synced) return;
  if (!watcher_online()) return;
  onion_notify(0, "[PS5 Volume Bridge] Ready - volume controls are active.");
  LOG_INFO("ps5vol: ready notification sent (watcher online, WiiM synced)");
  notified = true;
}

} // namespace

namespace ps5vol {

void runtime_status_refresh() {
  const int shell_pid = (int)onion_find_pid("SceShellUI");
  int watcher_pid = 0;
  pid_t raw_watcher_pid = -1;
  if (onion_ready_read_pid(kShellUiMarker, &raw_watcher_pid))
    watcher_pid = (int)raw_watcher_pid;
  const bool online = shell_pid > 1 && watcher_pid == shell_pid &&
                      onion_proc_is_alive(watcher_pid);
  g_cached_shell_pid.store(shell_pid, std::memory_order_relaxed);
  g_cached_watcher_pid.store(watcher_pid, std::memory_order_relaxed);
  g_cached_watcher_online.store(online, std::memory_order_relaxed);
}

RuntimeStatus runtime_status_get() {
  RuntimeStatus status{};
  status.shell_pid = g_cached_shell_pid.load(std::memory_order_relaxed);
  status.watcher_pid = g_cached_watcher_pid.load(std::memory_order_relaxed);
  status.watcher_online =
      g_cached_watcher_online.load(std::memory_order_relaxed);
  status.inject_failures = g_inject_failures.load(std::memory_order_relaxed);
  status.inject_gave_up = g_inject_gave_up.load(std::memory_order_relaxed);
  return status;
}

bool watcher_online_runtime() {
  return runtime_status_get().watcher_online;
}

} // namespace ps5vol

int main() {
  (void)syscall(SYS_thr_set_name, -1, "ps5vol.elf");
  payload_args_t *args = payload_get_args();
  if (args) kernel_base = args->kdata_base_addr;
  const int priv_rc = elfldr_raise_privileges(getpid());

  const int mkdir_errno = mkdir(kLogDir, 0755) == 0 ? 0 : errno;
  if (mkdir_errno == EEXIST) (void)chmod(kLogDir, 0755);
  onion_log_configure("PS5Vol", kLogPath);
  onion_log_configure_crash(kCrashLogPath);
  onion_notify_set_send(
      reinterpret_cast<onion_notify_send_fn>(sceKernelSendNotificationRequest));
  install_crash_handler();
  if (!args) LOG_ERROR("ps5vol: no payload args; kernel_base unknown");
  if (priv_rc != 0)
    LOG_ERROR("ps5vol: raising privileges failed rc=%d", priv_rc);
  if (mkdir_errno != 0 && mkdir_errno != EEXIST)
    LOG_ERROR("ps5vol: mkdir %s failed errno=%d", kLogDir, mkdir_errno);

  if (alive_marker(kHostMarker, "ps5vol.elf")) {
    LOG_WARN("ps5vol: already running; exiting");
    return 0;
  }
  (void)onion_ready_signal_pid(kHostMarker, getpid());

  ps5vol::runtime_status_refresh();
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
    ps5vol::runtime_status_refresh();
    maybe_notify_ready();
    sleep(1);
  }
}
