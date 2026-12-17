/* PS5 volume bridge: read-only controller watcher in SceShellUI.
 *
 * Hooks the system UI's GamePad.GetData, watches the configured modifier +
 * volume axis for volume and double-tap modifier for mute, and sends
 * one-byte events to the bridge payload over UDP loopback. Controls are read
 * from /user/data/ps5vol/config.ini (the SceShellUI view of
 * /data/ps5vol/config.ini) and refreshed about once a second. Nothing is
 * drawn and no game input is consumed or changed.
 *
 * Based on the ShellUI bootstrap in OnionHEN / fps-monitor-panel
 * (Copyright (C) 2026 OnionHEN / LightningMods, GPL-3.0-or-later).
 */
#include "config_util.hpp"
#include "defs.h"
#include "external_symbols.hpp"
#include "raw_capture_util.hpp"
#include "vol_watcher.hpp"

#include <onion/detour.h>
#include <onion/log.h>
#include <onion/ready.h>

/* libonion_proc defines these with C linkage, but onion/proc.h does not say
 * so; include it inside extern "C" to match. */
extern "C" {
#include <onion/proc.h>
#include <onion/ucred.h>
}

#include <ps5/kernel.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint16_t kEventPort = 39032;
constexpr uint16_t kRawPort = 39033;
constexpr uint16_t kRawControlPort = 39034;
constexpr int64_t kRawCaptureMs = 2000;
constexpr const char *kReadyMarker = "ps5vol_ui2";
constexpr const char *kConfigPath = "/user/data/ps5vol/config.ini";
constexpr unsigned kConfigPollSec = 1;
constexpr unsigned kKeepAliveSleepSec = 0x100000;

struct GamePadData {
  bool Skip;
  uint32_t Buttons;
  uint32_t ButtonsPrev;
  uint32_t ButtonsDown;
  uint32_t ButtonsUp;
  float AnalogLeftX;
  float AnalogLeftY;
  float AnalogRightX;
  float AnalogRightY;
};

using GetDataFn = GamePadData (*)(int);
GetDataFn g_get_data = nullptr;

struct AuthIdGuard {
  pid_t pid;
  uintptr_t old_authid;
  ~AuthIdGuard() { set_proc_authid(pid, old_authid); }
};

int64_t monotonic_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int open_loopback_sender(uint16_t port, sockaddr_in &addr) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  std::memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return fd;
}

enum class SendResult { Sent, WouldBlock, Failed };

SendResult send_loopback_datagram(int &fd, sockaddr_in &addr, uint16_t port,
                                  int64_t &retry_ms, const void *data,
                                  size_t len, const char *kind) {
  if (fd < 0) {
    const int64_t now = monotonic_ms();
    if (now < retry_ms) return SendResult::Failed;
    fd = open_loopback_sender(port, addr);
    if (fd < 0) {
      retry_ms = now + 2000;
      LOG_ERROR("ps5vol-ui: %s socket failed errno=%d", kind, errno);
      return SendResult::Failed;
    }
  }
  ssize_t n;
  do {
    n = sendto(fd, data, len, 0, reinterpret_cast<sockaddr *>(&addr),
               sizeof(addr));
  } while (n < 0 && errno == EINTR);
  if (n == static_cast<ssize_t>(len)) return SendResult::Sent;
  if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
    return SendResult::WouldBlock;
  const int err = n < 0 ? errno : EIO;
  close(fd);
  fd = -1;
  retry_ms = monotonic_ms() + 2000;
  LOG_ERROR("ps5vol-ui: %s send failed errno=%d; recreating", kind, err);
  return SendResult::Failed;
}

int g_udp_fd = -1;
sockaddr_in g_udp_addr{};
int64_t g_udp_retry_ms = 0;
constexpr size_t kPendingEventMax = 8;
constexpr int64_t kPendingSendMaxAgeMs = 500;
char g_pending_events[kPendingEventMax] = {};
size_t g_pending_event_count = 0;
int64_t g_pending_events_ms = 0;

void clear_pending_events() {
  g_pending_event_count = 0;
  g_pending_events_ms = 0;
}

/* Retry transient EAGAIN event sends on subsequent hook calls, preserving a
 * short bounded queue and discarding anything older than a few frames so a
 * stalled socket cannot replay stale volume changes later. */
void flush_pending_events() {
  if (g_pending_event_count == 0) return;
  if (monotonic_ms() - g_pending_events_ms > kPendingSendMaxAgeMs) {
    clear_pending_events();
    return;
  }
  while (g_pending_event_count > 0) {
    const SendResult r =
        send_loopback_datagram(g_udp_fd, g_udp_addr, kEventPort, g_udp_retry_ms,
                               &g_pending_events[0], 1, "UDP");
    if (r == SendResult::WouldBlock) return;
    if (r == SendResult::Failed) {
      clear_pending_events();
      return;
    }
    --g_pending_event_count;
    if (g_pending_event_count > 0)
      std::memmove(g_pending_events, g_pending_events + 1,
                   g_pending_event_count);
  }
  g_pending_events_ms = 0;
}

void send_event(char event) {
  if (g_pending_event_count > 0) {
    flush_pending_events();
    if (g_pending_event_count > 0) {
      if (g_pending_event_count == kPendingEventMax) {
        std::memmove(g_pending_events, g_pending_events + 1,
                     kPendingEventMax - 1);
        --g_pending_event_count;
      }
      g_pending_events[g_pending_event_count++] = event;
      return;
    }
  }
  const SendResult r = send_loopback_datagram(g_udp_fd, g_udp_addr, kEventPort,
                                              g_udp_retry_ms, &event, 1, "UDP");
  if (r == SendResult::WouldBlock) {
    g_pending_events[0] = event;
    g_pending_event_count = 1;
    g_pending_events_ms = monotonic_ms();
  }
}

int g_raw_fd = -1;
sockaddr_in g_raw_addr{};
int64_t g_raw_retry_ms = 0;
std::atomic<uint32_t> g_raw_session{0};
bool g_raw_pending = false;
unsigned char g_raw_pending_packet[8] = {};
int64_t g_raw_pending_ms = 0;

void clear_pending_raw() {
  g_raw_pending = false;
  g_raw_pending_ms = 0;
}

/* Raw snapshots are idempotent: only the latest pending snapshot matters. */
void flush_pending_raw() {
  if (!g_raw_pending) return;
  if (monotonic_ms() - g_raw_pending_ms > kPendingSendMaxAgeMs) {
    clear_pending_raw();
    return;
  }
  const SendResult r = send_loopback_datagram(
      g_raw_fd, g_raw_addr, kRawPort, g_raw_retry_ms, g_raw_pending_packet,
      sizeof(g_raw_pending_packet), "raw UDP");
  if (r == SendResult::Sent) clear_pending_raw();
  if (r == SendResult::Failed) clear_pending_raw();
}

/* Raw button snapshots for the settings page's press-to-bind capture. Only
 * the primary controller (device index 0) is sent, and only when the
 * supported-button mask changes or the host arms a new capture session. */
void send_raw_buttons(uint32_t mask) {
  const uint32_t session = g_raw_session.load(std::memory_order_acquire);
  unsigned char packet[8] = {
      static_cast<unsigned char>(mask & 0xff),
      static_cast<unsigned char>((mask >> 8) & 0xff),
      static_cast<unsigned char>((mask >> 16) & 0xff),
      static_cast<unsigned char>((mask >> 24) & 0xff),
      static_cast<unsigned char>(session & 0xff),
      static_cast<unsigned char>((session >> 8) & 0xff),
      static_cast<unsigned char>((session >> 16) & 0xff),
      static_cast<unsigned char>((session >> 24) & 0xff),
  };
  std::memcpy(g_raw_pending_packet, packet, sizeof(packet));
  const SendResult r =
      send_loopback_datagram(g_raw_fd, g_raw_addr, kRawPort, g_raw_retry_ms,
                             packet, sizeof(packet), "raw UDP");
  if (r == SendResult::Sent || r == SendResult::Failed) {
    clear_pending_raw();
  } else {
    g_raw_pending = true;
    g_raw_pending_ms = monotonic_ms();
  }
}

/* Press-to-bind capture is armed by the host over UDP when the settings page
 * polls /api/learn. Raw button packets are only streamed while a capture is
 * armed, so ordinary gameplay button presses do not wake the host worker.
 * 'S' start packets carry a capture session ID echoed in raw packets so the
 * host can drop packets queued from a previous capture. */
int g_raw_control_fd = -1;
std::atomic<bool> g_raw_capture_active{false};
std::atomic<bool> g_raw_capture_always{false};
std::atomic<bool> g_raw_sync_requested{false};

bool init_raw_capture_control() {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd >= 0) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kRawControlPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
      g_raw_control_fd = fd;
      return true;
    }
    const int err = errno;
    close(fd);
    errno = err;
  }
  g_raw_capture_always.store(true, std::memory_order_release);
  g_raw_sync_requested.store(true, std::memory_order_release);
  LOG_WARN("ps5vol-ui: raw capture control bind failed errno=%d; "
           "streaming raw buttons continuously",
           errno);
  return false;
}

void fallback_raw_capture_always(const char *reason, int value) {
  LOG_WARN("ps5vol-ui: %s %d; streaming raw buttons continuously", reason,
           value);
  /* Session 0 is the host's explicit legacy/fallback path, so reset any old
   * nonzero session before switching to continuous streaming. */
  g_raw_session.store(0, std::memory_order_release);
  g_raw_capture_always.store(true, std::memory_order_release);
  g_raw_capture_active.store(false, std::memory_order_release);
  g_raw_sync_requested.store(true, std::memory_order_release);
  if (g_raw_control_fd >= 0) {
    close(g_raw_control_fd);
    g_raw_control_fd = -1;
  }
}

void *raw_capture_thread(void *) {
  int64_t deadline_ms = 0;
  for (;;) {
    const bool active = g_raw_capture_active.load(std::memory_order_relaxed);
    int timeout = -1;
    if (active) {
      const int64_t left = deadline_ms - monotonic_ms();
      timeout = left > 0 ? (int)left : 0;
    }
    pollfd pfd{};
    pfd.fd = g_raw_control_fd;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, timeout);
    if (pr < 0) {
      if (errno == EINTR) continue;
      fallback_raw_capture_always("raw capture control poll failed errno=",
                                  errno);
      return nullptr;
    }
    if (pr == 0) {
      g_raw_capture_active.store(false, std::memory_order_release);
      deadline_ms = 0;
      continue;
    }
    if (!(pfd.revents & POLLIN)) {
      if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        fallback_raw_capture_always("raw capture control error revents=",
                                    (int)pfd.revents);
        return nullptr;
      }
      continue;
    }
    char buf[32];
    bool force_sync = false;
    bool got_packet = false;
    bool recv_failed = false;
    for (;;) {
      const ssize_t n = recv(g_raw_control_fd, buf, sizeof(buf), 0);
      if (n > 0) {
        got_packet = true;
        if (buf[0] == 'S') {
          force_sync = true;
          const uint32_t session =
              ps5vol::decode_raw_start_session(buf, static_cast<size_t>(n));
          if (session != 0)
            g_raw_session.store(session, std::memory_order_release);
        }
        continue;
      }
      if (n == 0) break;
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) break;
      recv_failed = true;
      break;
    }
    if (recv_failed) {
      fallback_raw_capture_always("raw capture control recv failed errno=",
                                  errno);
      return nullptr;
    }
    if (!got_packet) {
      usleep(10 * 1000);
      continue;
    }
    const bool was_active =
        g_raw_capture_active.load(std::memory_order_relaxed);
    deadline_ms = monotonic_ms() + kRawCaptureMs;
    if (!was_active) {
      g_raw_capture_active.store(true, std::memory_order_release);
      g_raw_sync_requested.store(true, std::memory_order_release);
    } else if (force_sync) {
      g_raw_sync_requested.store(true, std::memory_order_release);
    }
  }
  return nullptr;
}

void close_raw_capture_control() {
  if (g_raw_control_fd >= 0) {
    close(g_raw_control_fd);
    g_raw_control_fd = -1;
  }
}

void start_raw_capture_thread() {
  if (g_raw_control_fd < 0) return;
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, raw_capture_thread, nullptr);
  if (rc == 0) {
    pthread_detach(thread);
    return;
  }
  fallback_raw_capture_always("raw capture thread failed rc=", rc);
}

pthread_mutex_t g_hook_mu = PTHREAD_MUTEX_INITIALIZER;
ps5vol::PadState g_pads[4];
uint32_t g_pads_gen[4] = {};
uint32_t g_prev_raw_buttons = 0;

/* Controls are published lock-free as one packed snapshot: modifier mask in
 * the low 32 bits, axis in bits 32-33, generation in bits 34-63. The config
 * thread only stores on change and the hook only does a single atomic load. */
constexpr unsigned kControlGenShift = 34;
constexpr uint32_t kControlGenMask = (1u << 30) - 1u;
std::atomic<uint64_t> g_controls_snapshot{0};
std::atomic<uint32_t> g_controls_epoch{0};
ps5vol::Controls g_loaded_controls; /* main before thread start, then watcher */

uint64_t pack_controls(const ps5vol::Controls &controls, uint32_t gen) {
  return (static_cast<uint64_t>(gen & kControlGenMask) << kControlGenShift) |
         (static_cast<uint64_t>(static_cast<uint8_t>(controls.axis) & 3u)
          << 32) |
         static_cast<uint64_t>(controls.modifier_mask);
}

ps5vol::Controls unpack_controls(uint64_t snapshot) {
  ps5vol::Controls controls;
  controls.modifier_mask = static_cast<uint32_t>(snapshot);
  const uint8_t axis = static_cast<uint8_t>((snapshot >> 32) & 3u);
  controls.axis = axis <= static_cast<uint8_t>(ps5vol::Axis::Dpad)
                      ? static_cast<ps5vol::Axis>(axis)
                      : ps5vol::Axis::RightY;
  return controls;
}

void publish_controls(const ps5vol::Controls &controls) {
  const uint32_t gen =
      g_controls_epoch.fetch_add(1, std::memory_order_relaxed) + 1;
  g_controls_snapshot.store(pack_controls(controls, gen),
                            std::memory_order_release);
}

const char *axis_name(ps5vol::Axis a) {
  switch (a) {
  case ps5vol::Axis::LeftY:
    return "left_y";
  case ps5vol::Axis::Dpad:
    return "dpad";
  case ps5vol::Axis::RightY:
  default:
    return "right_y";
  }
}

/* Reads control_modifier / control_axis from config.ini. Missing or invalid
 * values leave the defaults (R3 + right stick). The parsed result is cached
 * briefly and invalidated by stat changes (atomic saves change the inode) so
 * the background poller does not reopen/parse the file every second. */
struct ControlsCache {
  bool valid = false;
  bool have_stat = false;
  dev_t dev = 0;
  ino_t ino = 0;
  off_t size = 0;
  time_t mtime = 0;
  time_t ctime = 0;
  int64_t read_ms = 0;
  ps5vol::Controls controls;
};
ControlsCache g_controls_cache;
constexpr int64_t kControlsCacheMs = 2500;

void load_controls(ps5vol::Controls &out) {
  ps5vol::Controls loaded;
  struct stat st {};
  const bool have_stat = stat(kConfigPath, &st) == 0;
  const int64_t now = monotonic_ms();
  if (g_controls_cache.valid && g_controls_cache.have_stat == have_stat &&
      (!have_stat || (g_controls_cache.dev == st.st_dev &&
                      g_controls_cache.ino == st.st_ino &&
                      g_controls_cache.size == st.st_size &&
                      g_controls_cache.mtime == st.st_mtime &&
                      g_controls_cache.ctime == st.st_ctime)) &&
      now - g_controls_cache.read_ms < kControlsCacheMs) {
    out = g_controls_cache.controls;
    return;
  }

  std::string text;
  if (ps5vol::web::read_config_file(kConfigPath, text) ==
      ps5vol::web::ConfigReadStatus::Ok) {
    const ps5vol::web::ConfigValues values =
        ps5vol::web::parse_config_text(text);
    uint32_t mask = 0;
    if (ps5vol::modifier_mask(values.control_modifier, mask))
      loaded.modifier_mask = mask;
    if (values.control_axis == "left_y")
      loaded.axis = ps5vol::Axis::LeftY;
    else if (values.control_axis == "dpad")
      loaded.axis = ps5vol::Axis::Dpad;
    else
      loaded.axis = ps5vol::Axis::RightY;
  }
  g_controls_cache.valid = true;
  g_controls_cache.have_stat = have_stat;
  if (have_stat) {
    g_controls_cache.dev = st.st_dev;
    g_controls_cache.ino = st.st_ino;
    g_controls_cache.size = st.st_size;
    g_controls_cache.mtime = st.st_mtime;
    g_controls_cache.ctime = st.st_ctime;
  }
  g_controls_cache.read_ms = now;
  g_controls_cache.controls = loaded;
  out = loaded;
}

/* Reads config on a background thread so the GamePad.GetData hook never does
 * filesystem I/O on the ShellUI thread. Controls are published as a packed
 * atomic snapshot; its generation resets in-progress gestures when controls
 * change. Invalid or missing entries silently fall back to defaults. */
void load_initial_controls() {
  ps5vol::Controls next;
  load_controls(next);
  g_loaded_controls = next;
  publish_controls(next);
  LOG_INFO("ps5vol-ui: controls modifier=0x%x axis=%s", next.modifier_mask,
           axis_name(next.axis));
}

void *config_watcher_thread(void *) {
  for (;;) {
    sleep(kConfigPollSec);
    ps5vol::Controls next;
    load_controls(next);
    if (next.modifier_mask != g_loaded_controls.modifier_mask ||
        next.axis != g_loaded_controls.axis) {
      g_loaded_controls = next;
      publish_controls(next);
      LOG_INFO("ps5vol-ui: controls modifier=0x%x axis=%s", next.modifier_mask,
               axis_name(next.axis));
    }
  }
  return nullptr;
}

GamePadData GetData_hook(int device_index) {
  const GamePadData d = g_get_data(device_index);
  if (device_index != 0 && (device_index < 0 || device_index >= 4)) return d;

  const uint64_t control_snapshot =
      g_controls_snapshot.load(std::memory_order_acquire);
  const uint32_t gen =
      static_cast<uint32_t>(control_snapshot >> kControlGenShift);
  const ps5vol::Controls controls = unpack_controls(control_snapshot);

  pthread_mutex_lock(&g_hook_mu);
  flush_pending_events();
  flush_pending_raw();
  if (device_index == 0) {
    const uint32_t raw =
        static_cast<uint32_t>(d.Buttons) & ps5vol::kSupportedMask;
    const bool sync =
        g_raw_sync_requested.load(std::memory_order_relaxed) &&
        g_raw_sync_requested.exchange(false, std::memory_order_acq_rel);
    const bool changed = raw != g_prev_raw_buttons;
    if (changed) g_prev_raw_buttons = raw;
    if (changed || sync) {
      if (g_raw_capture_always.load(std::memory_order_relaxed) ||
          g_raw_capture_active.load(std::memory_order_acquire)) {
        send_raw_buttons(raw);
      }
    }
  }

  if (device_index >= 0 && device_index < 4) {
    if (g_pads_gen[device_index] != gen) {
      g_pads[device_index] = ps5vol::PadState{};
      g_pads_gen[device_index] = gen;
    }
    const uint32_t buttons = static_cast<uint32_t>(d.Buttons);
    char events[4];
    const int n = ps5vol::pad_update_lazy(
        g_pads[device_index], buttons, controls, d.AnalogRightY, d.AnalogLeftY,
        []() { return monotonic_ms(); }, events);
    for (int i = 0; i < n; ++i)
      send_event(events[i]);
  }
  pthread_mutex_unlock(&g_hook_mu);
  return d;
}

bool resolve_symbols(pid_t pid) {
  const int libkernelsys = get_module_handle(pid, "libkernel_sys.sprx");
  KERNEL_DLSYM(libkernelsys, sceKernelMprotect);

  const int libmono = get_module_handle(pid, "libmonosgen-2.0.sprx");
  KERNEL_DLSYM(libmono, mono_get_root_domain);
  KERNEL_DLSYM(libmono, mono_thread_attach);
  KERNEL_DLSYM(libmono, mono_domain_assembly_open);
  KERNEL_DLSYM(libmono, mono_assembly_get_image);
  KERNEL_DLSYM(libmono, mono_class_from_name);
  KERNEL_DLSYM(libmono, mono_class_get_method_from_name);
  KERNEL_DLSYM(libmono, mono_compile_method);

  const bool ok = sceKernelMprotect && mono_get_root_domain &&
                  mono_thread_attach && mono_domain_assembly_open &&
                  mono_assembly_get_image && mono_class_from_name &&
                  mono_class_get_method_from_name && mono_compile_method;
  if (!ok) {
    LOG_ERROR("ps5vol-ui: symbol resolution failed (kernel_sys=%d mono=%d)",
              libkernelsys, libmono);
  }
  return ok;
}

MonoImage *load_assembly(pid_t pid, const char *dll) {
  char path[512];
  snprintf(path, sizeof(path), "/system_ex/common_ex/lib/%s", dll);
  MonoAssembly *assembly = mono_domain_assembly_open(Root_Domain, path);
  if (!assembly) {
    LOG_ERROR("ps5vol-ui: cannot open assembly %s (pid=%d)", path, (int)pid);
    return nullptr;
  }
  MonoImage *image = mono_assembly_get_image(assembly);
  if (!image) LOG_ERROR("ps5vol-ui: cannot get image for %s", path);
  return image;
}

bool install_pad_hook() {
  MonoImage *core = load_assembly(getpid(), "Sce.PlayStation.Core.dll");
  if (!core) return false;
  MonoClass *gamepad =
      mono_class_from_name(core, "Sce.PlayStation.Core.Input", "GamePad");
  if (!gamepad) {
    LOG_ERROR("ps5vol-ui: GamePad class not found");
    return false;
  }
  MonoMethod *getdata = mono_class_get_method_from_name(gamepad, "GetData", 1);
  if (!getdata) {
    LOG_ERROR("ps5vol-ui: GamePad.GetData not found");
    return false;
  }
  const uint64_t addr = mono_compile_method(getdata);
  if (!addr) {
    LOG_ERROR("ps5vol-ui: GamePad.GetData failed to compile");
    return false;
  }
  if (!InstallDetour(addr, reinterpret_cast<void *>(&GetData_hook),
                     reinterpret_cast<void **>(&g_get_data))) {
    LOG_ERROR("ps5vol-ui: GamePad.GetData detour failed at 0x%lx",
              (unsigned long)addr);
    return false;
  }
  LOG_INFO("ps5vol-ui: GamePad.GetData hooked at 0x%lx", (unsigned long)addr);
  return true;
}

} // namespace

int main(int argc, char const *argv[]) {
  (void)argc;
  (void)argv;

  const pid_t pid = getpid();
  {
    AuthIdGuard auth{pid, set_ucred_to_ptrace()};
    onion_log_configure("PS5VolUI", "/user/data/ps5vol/shellui.log");
    LOG_INFO("ps5vol-ui: module start pid=%d", (int)pid);
    if (auth.old_authid == 0)
      LOG_WARN("ps5vol-ui: authid elevation failed for pid=%d", (int)pid);

    load_initial_controls();
    (void)init_raw_capture_control();

    if (!resolve_symbols(pid)) {
      close_raw_capture_control();
      return -1;
    }

    Root_Domain = mono_get_root_domain();
    if (!Root_Domain) {
      LOG_ERROR("ps5vol-ui: no Mono root domain");
      close_raw_capture_control();
      return -1;
    }
    if (!mono_thread_attach(Root_Domain))
      LOG_WARN("ps5vol-ui: mono_thread_attach returned null");

    if (!install_pad_hook()) {
      close_raw_capture_control();
      return -1;
    }
  }

  (void)onion_ready_signal_pid(kReadyMarker, pid);
  LOG_INFO("ps5vol-ui: watcher online pid=%d port=%u", (int)pid, kEventPort);
  start_raw_capture_thread();
  pthread_t config_thread;
  if (pthread_create(&config_thread, nullptr, config_watcher_thread, nullptr) ==
      0) {
    pthread_detach(config_thread);
  } else {
    LOG_WARN(
        "ps5vol-ui: config watcher thread failed; controls will stay fixed");
  }
  while (true)
    sleep(kKeepAliveSleepSec);
}
