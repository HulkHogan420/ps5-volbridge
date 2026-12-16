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
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint16_t kEventPort = 39032;
constexpr uint16_t kRawPort = 39033;
constexpr const char *kReadyMarker = "ps5vol_ui2";
constexpr const char *kConfigPath = "/user/data/ps5vol/config.ini";
constexpr int64_t kConfigCheckEveryMs = 1000;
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
sockaddr_in g_udp_addr {};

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
sockaddr_in g_raw_addr {};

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

ps5vol::PadState g_pads[4];
ps5vol::Controls g_controls;
bool g_controls_initialized = false;
int64_t g_last_config_check_ms = 0;

struct ModToken {
  const char *id;
  uint32_t bit;
};

/* Canonical order, shared with the settings server and web page. */
constexpr ModToken kModifierTokens[] = {
    {"l1", ps5vol::kL1},         {"r1", ps5vol::kR1},
    {"l2", ps5vol::kL2},         {"r2", ps5vol::kR2},
    {"l3", ps5vol::kL3},         {"r3", ps5vol::kR3},
    {"touchpad", ps5vol::kTouchPad}, {"options", ps5vol::kOptions},
    {"create", ps5vol::kCreate}, {"up", ps5vol::kUp},
    {"down", ps5vol::kDown},     {"left", ps5vol::kLeft},
    {"right", ps5vol::kRight},   {"triangle", ps5vol::kTriangle},
    {"circle", ps5vol::kCircle}, {"cross", ps5vol::kCross},
    {"square", ps5vol::kSquare},
};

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

char *trim_ws(char *s);

/* Parses a '+' separated list of button ids (1-4 buttons). Legacy single
 * values l1_r1 / l1r1 / touch_pad are accepted too. */
bool parse_modifier_mask(const char *value_in, uint32_t &out) {
  if (!value_in || !*value_in)
    return false;
  char buf[160];
  if (std::strcmp(value_in, "l1_r1") == 0 || std::strcmp(value_in, "l1r1") == 0)
    snprintf(buf, sizeof(buf), "l1+r1");
  else if (std::strcmp(value_in, "touch_pad") == 0)
    snprintf(buf, sizeof(buf), "touchpad");
  else
    snprintf(buf, sizeof(buf), "%s", value_in);

  uint32_t mask = 0;
  int count = 0;
  char *save = nullptr;
  for (char *tok = strtok_r(buf, "+", &save); tok;
       tok = strtok_r(nullptr, "+", &save)) {
    char *name = trim_ws(tok);
    if (*name == 0)
      continue;
    bool found = false;
    for (const ModToken &t : kModifierTokens) {
      if (std::strcmp(name, t.id) == 0) {
        mask |= t.bit;
        found = true;
        break;
      }
    }
    if (!found || ++count > 4)
      return false;
  }
  if (mask == 0 || (mask & ~ps5vol::kSupportedMask) != 0)
    return false;
  out = mask;
  return true;
}

bool parse_axis(const char *s, ps5vol::Axis &out) {
  if (std::strcmp(s, "right_y") == 0 || std::strcmp(s, "right") == 0)
    out = ps5vol::Axis::RightY;
  else if (std::strcmp(s, "left_y") == 0 || std::strcmp(s, "left") == 0)
    out = ps5vol::Axis::LeftY;
  else if (std::strcmp(s, "dpad") == 0 || std::strcmp(s, "d-pad") == 0)
    out = ps5vol::Axis::Dpad;
  else
    return false;
  return true;
}

char *trim_ws(char *s) {
  while (*s == ' ' || *s == '\t')
    ++s;
  char *end = s + std::strlen(s);
  while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                     end[-1] == '\n'))
    *--end = 0;
  return s;
}

/* Reads control_modifier / control_axis from config.ini. Missing or invalid
 * values leave the defaults (R3 + right stick). */
void load_controls(ps5vol::Controls &out) {
  out = ps5vol::Controls {};
  const int fd = open(kConfigPath, O_RDONLY);
  if (fd < 0)
    return;
  char buf[2048];
  const ssize_t n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n <= 0)
    return;
  buf[n] = 0;

  char *save = nullptr;
  for (char *line = strtok_r(buf, "\n", &save); line;
       line = strtok_r(nullptr, "\n", &save)) {
    char *text = trim_ws(line);
    if (*text == 0 || *text == '#' || *text == ';')
      continue;
    char *eq = std::strchr(text, '=');
    if (!eq)
      continue;
    *eq = 0;
    char *key = trim_ws(text);
    char *value = trim_ws(eq + 1);
    if (std::strcmp(key, "control_modifier") == 0) {
      uint32_t mask = 0;
      if (parse_modifier_mask(value, mask))
        out.modifier_mask = mask;
    } else if (std::strcmp(key, "control_axis") == 0) {
      ps5vol::Axis a;
      if (parse_axis(value, a))
        out.axis = a;
    }
  }
}

/* Re-reads config at most once per second while the hook is being polled.
 * Invalid or missing entries silently fall back to defaults. */
void refresh_controls(int64_t now_ms, bool force) {
  if (!force && now_ms - g_last_config_check_ms < kConfigCheckEveryMs)
    return;
  g_last_config_check_ms = now_ms;

  ps5vol::Controls next;
  load_controls(next);
  if (!g_controls_initialized ||
      next.modifier_mask != g_controls.modifier_mask ||
      next.axis != g_controls.axis) {
    g_controls = next;
    g_controls_initialized = true;
    for (ps5vol::PadState &p : g_pads)
      p = ps5vol::PadState {};
    LOG_INFO("ps5vol-ui: controls modifier=0x%x axis=%s",
             g_controls.modifier_mask, axis_name(g_controls.axis));
  }
}

GamePadData GetData_hook(int device_index) {
  static uint32_t g_prev_raw_buttons = 0;
  const GamePadData d = g_get_data(device_index);
  const int64_t now = monotonic_ms();
  refresh_controls(now, false);

  if (device_index == 0) {
    const uint32_t raw =
        static_cast<uint32_t>(d.Buttons) & ps5vol::kSupportedMask;
    if (raw != g_prev_raw_buttons) {
      g_prev_raw_buttons = raw;
      send_raw_buttons(raw);
    }
  }

  if (device_index >= 0 && device_index < 4) {
    char events[4];
    const int n = ps5vol::pad_update(
        g_pads[device_index], static_cast<uint32_t>(d.Buttons), g_controls,
        d.AnalogRightY, d.AnalogLeftY, now, events);
    for (int i = 0; i < n; ++i)
      send_event(events[i]);
  }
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
  if (!image)
    LOG_ERROR("ps5vol-ui: cannot get image for %s", path);
  return image;
}

bool install_pad_hook() {
  MonoImage *core = load_assembly(getpid(), "Sce.PlayStation.Core.dll");
  if (!core)
    return false;
  MonoClass *gamepad = mono_class_from_name(core, "Sce.PlayStation.Core.Input",
                                            "GamePad");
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

    refresh_controls(monotonic_ms(), true);

    if (!resolve_symbols(pid))
      return -1;

    Root_Domain = mono_get_root_domain();
    if (!Root_Domain) {
      LOG_ERROR("ps5vol-ui: no Mono root domain");
      return -1;
    }
    if (!mono_thread_attach(Root_Domain))
      LOG_WARN("ps5vol-ui: mono_thread_attach returned null");

    if (!install_pad_hook())
      return -1;
  }

  (void)onion_ready_signal_pid(kReadyMarker, pid);
  LOG_INFO("ps5vol-ui: watcher online pid=%d port=%u", (int)pid, kEventPort);
  while (true)
    sleep(kKeepAliveSleepSec);
}
