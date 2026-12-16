/* PS5 volume bridge: read-only controller watcher in SceShellUI.
 *
 * Hooks the system UI's GamePad.GetData, watches hold-R3 + right-stick
 * up/down for volume and double-tap R3 for mute, and sends one-byte events
 * to the bridge payload over UDP loopback. Nothing is drawn and no game
 * input is consumed or changed.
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
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>

namespace {

constexpr uint16_t kEventPort = 39032;
constexpr const char *kReadyMarker = "ps5vol_ui2";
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

ps5vol::PadState g_pads[4];

GamePadData GetData_hook(int device_index) {
  const GamePadData d = g_get_data(device_index);
  if (device_index >= 0 && device_index < 4) {
    char events[4];
    const int n = ps5vol::pad_update(
        g_pads[device_index], static_cast<uint32_t>(d.Buttons), d.AnalogRightY,
        monotonic_ms(), events);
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
