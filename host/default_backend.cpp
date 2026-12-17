// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings_server.hpp"

#include "discover.hpp"
#include "home_tile.hpp"
#include "net_bridge.hpp"
#include "runtime_status.hpp"

namespace ps5vol::host {

namespace {

class DefaultSettingsBackend final : public SettingsBackend {
public:
  NetBridgeState net_state() override {
    NetBridgeState state{};
    net_bridge_get_state(&state);
    return state;
  }
  void request_reload() override { net_bridge_request_reload(); }
  void arm_raw_capture(bool start, RawInputState *snapshot) override {
    net_bridge_arm_raw_capture(start, snapshot);
  }
  bool send_event(char event) override { return net_bridge_send_event(event); }
  std::string discover_wiim_json(int timeout_ms) override {
    return discovery_service().discover(timeout_ms);
  }
  RuntimeStatus runtime_status() override {
    return ps5vol::runtime_status_get();
  }
  HomeTileState tile_state() override { return home_tile_service().state(); }
};

} // namespace

int settings_server_start_default() {
  static DefaultSettingsBackend backend;
  return settings_server_start(backend, config_store());
}

} // namespace ps5vol::host
