// SPDX-License-Identifier: GPL-3.0-or-later
/* LAN settings page and JSON/form HTTP API for the PS5 volume bridge. */
#pragma once

#include "config_store.hpp"
#include "home_tile.hpp"
#include "net_bridge.hpp"
#include "outputs/output_registry.hpp"
#include "outputs/profile.hpp"
#include "runtime_status.hpp"

#include <map>
#include <string>
#include <vector>

namespace ps5vol::host {

inline constexpr int kSettingsPort = 8085;

struct OutputProbeResult {
  bool ok = false;
  int volume = -1;
  int mute = -1;
  std::string error;
};

struct OutputPairResult {
  bool ok = false;
  bool need_pin = false;
  std::string message;
  std::string error;
  std::map<std::string, std::string> credentials;
};

/* Host services used by the settings HTTP server. Keeping these behind an
 * interface lets host integration tests inject fakes without linking the
 * WiiM/PS5 networking, discovery or tile implementation. */
class SettingsBackend {
public:
  virtual ~SettingsBackend() = default;
  virtual NetBridgeState net_state() = 0;
  virtual void request_reload() = 0;
  virtual void arm_raw_capture(bool start, RawInputState *snapshot) = 0;
  virtual bool send_event(char event) = 0;
  virtual std::string discover_json(int timeout_ms) = 0;
  virtual RuntimeStatus runtime_status() = 0;
  virtual HomeTileState tile_state() = 0;
  virtual std::vector<OutputDescriptor> list_outputs() = 0;
  virtual void reload_outputs() = 0;
  virtual OutputProbeResult probe_output(const OutputProfile &profile,
                                         const OutputConfig &cfg) = 0;
  virtual OutputPairResult pair_output(const std::string &id,
                                       const std::string &ip,
                                       const std::string &pin) = 0;
};

/* Starts the settings HTTP server on kSettingsPort using the supplied
 * backend and config store. Returns 0 when the server thread was created. */
int settings_server_start(SettingsBackend &backend, ConfigStore &store);

/* Wires up the real host services. Implemented in default_backend.cpp. */
int settings_server_start_default();

} // namespace ps5vol::host
