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
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint16_t kEventPort = 39032;
constexpr uint16_t kRawPort = 39033;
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

int g_udp_fd = -2;
sockaddr_in g_udp_addr{};

void send_event(char event) {
  if (g_udp_fd == -2) {
    g_udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_udp_fd >= 0) {
      std::memset(&g_udp_addr, 0, sizeof(g_udp_addr));
      g_udp_addr.sin_family = AF_INET;
      g_udp_addr.sin_port = htons(kEventPort);
      g_udp_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    } else {
      LOG_ERROR("ps5vol-ui: UDP socket failed errno=%d", errno);
    }
  }
  if (g_udp_fd >= 0) {
    (void)sendto(g_udp_fd, &event, 1, 0,
                 reinterpret_cast<sockaddr *>(&g_udp_addr), sizeof(g_udp_addr));
  }
}

int g_raw_fd = -2;
sockaddr_in g_raw_addr{};

/* Raw button snapshots for the settings page's press-to-bind capture. Only
 * the primary controller (device index 0) is sent, and only when the
 * supported-button mask changes. */
void send_raw_buttons(uint32_t mask) {
  if (g_raw_fd == -2) {
    g_raw_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_raw_fd >= 0) {
      std::memset(&g_raw_addr, 0, sizeof(g_raw_addr));
      g_raw_addr.sin_family = AF_INET;
      g_raw_addr.sin_port = htons(kRawPort);
      g_raw_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    } else {
      LOG_ERROR("ps5vol-ui: raw UDP socket failed errno=%d", errno);
    }
  }
  if (g_raw_fd >= 0) {
    unsigned char packet[4] = {
        static_cast<unsigned char>(mask & 0xff),
        static_cast<unsigned char>((mask >> 8) & 0xff),
        static_cast<unsigned char>((mask >> 16) & 0xff),
        static_cast<unsigned char>((mask >> 24) & 0xff),
    };
    (void)sendto(g_raw_fd, packet, sizeof(packet), 0,
                 reinterpret_cast<sockaddr *>(&g_raw_addr), sizeof(g_raw_addr));
  }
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
 * values leave the defaults (R3 + right stick). */
void load_controls(ps5vol::Controls &out) {
  out = ps5vol::Controls{};
  std::string text;
  if (ps5vol::web::read_config_file(kConfigPath, text) !=
      ps5vol::web::ConfigReadStatus::Ok)
    return;
  const ps5vol::web::ConfigValues values = ps5vol::web::parse_config_text(text);
  uint32_t mask = 0;
  if (ps5vol::modifier_mask(values.control_modifier, mask))
    out.modifier_mask = mask;
  if (values.control_axis == "left_y")
    out.axis = ps5vol::Axis::LeftY;
  else if (values.control_axis == "dpad")
    out.axis = ps5vol::Axis::Dpad;
  else
    out.axis = ps5vol::Axis::RightY;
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
  if (device_index == 0) {
    const uint32_t raw =
        static_cast<uint32_t>(d.Buttons) & ps5vol::kSupportedMask;
    if (raw != g_prev_raw_buttons) {
      g_prev_raw_buttons = raw;
      send_raw_buttons(raw);
    }
  }

  if (device_index >= 0 && device_index < 4) {
    if (g_pads_gen[device_index] != gen) {
      g_pads[device_index] = ps5vol::PadState{};
      g_pads_gen[device_index] = gen;
    }
    const uint32_t buttons = static_cast<uint32_t>(d.Buttons);
    const bool needs_time = ps5vol::pad_update_needs_time(
        g_pads[device_index], buttons, controls, d.AnalogRightY, d.AnalogLeftY);
    const int64_t now = needs_time ? monotonic_ms() : 0;
    char events[4];
    const int n =
        ps5vol::pad_update(g_pads[device_index], buttons, controls,
                           d.AnalogRightY, d.AnalogLeftY, now, events);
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

    if (!resolve_symbols(pid)) return -1;

    Root_Domain = mono_get_root_domain();
    if (!Root_Domain) {
      LOG_ERROR("ps5vol-ui: no Mono root domain");
      return -1;
    }
    if (!mono_thread_attach(Root_Domain))
      LOG_WARN("ps5vol-ui: mono_thread_attach returned null");

    if (!install_pad_hook()) return -1;
  }

  (void)onion_ready_signal_pid(kReadyMarker, pid);
  LOG_INFO("ps5vol-ui: watcher online pid=%d port=%u", (int)pid, kEventPort);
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
