// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings_server.hpp"

#include "discover.hpp"
#include "home_tile.hpp"
#include "net_bridge.hpp"
#include "outputs/output_loader.hpp"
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
  std::string discover_json(int timeout_ms) override {
    std::vector<DiscoverableOutput> outputs;
    for (const OutputDescriptor &desc : output_registry().list()) {
      if (desc.discovery_rules.empty()) continue;
      DiscoverableOutput item;
      item.id = desc.id;
      item.display_name = desc.display_name;
      item.builtin = desc.builtin;
      item.rules = desc.discovery_rules;
      outputs.push_back(std::move(item));
    }
    return discovery_service().discover(timeout_ms, outputs);
  }
  RuntimeStatus runtime_status() override {
    return ps5vol::runtime_status_get();
  }
  HomeTileState tile_state() override { return home_tile_service().state(); }
  std::vector<OutputDescriptor> list_outputs() override {
    return output_registry().list();
  }
  void reload_outputs() override { reload_output_profiles_from_disk(); }
  OutputProbeResult probe_output(const OutputProfile &profile,
                                 const OutputConfig &cfg) override {
    NetBridgeProbeResult probed;
    (void)net_bridge_probe_output(profile, cfg, &probed);
    OutputProbeResult result;
    result.ok = probed.ok;
    result.volume = probed.volume;
    result.mute = probed.mute;
    result.error = probed.error;
    return result;
  }
  OutputPairResult pair_output(const std::string &id, const std::string &ip,
                               const std::string &pin) override {
    OutputPairResult result;
    auto backend = output_registry().create(id);
    if (!backend) {
      result.error = "output not found";
      return result;
    }
    OutputConfig cfg;
    cfg.id = id;
    cfg.ip = ip;
    cfg.scheme.clear();
    cfg.port = 0;
    (void)backend->configure(cfg);
    if (!backend->pairing_supported()) {
      result.error = "pairing is not supported by this output";
      return result;
    }
    if (!backend->pair(pin, result.credentials, result.error)) {
      if (backend->pair_needs_pin() && pin.empty())
        result.need_pin = true;
      else
        result.error = result.error.empty() ? "pairing failed" : result.error;
      return result;
    }
    result.ok = true;
    result.message = "paired";
    return result;
  }
};

} // namespace

int settings_server_start_default() {
  static DefaultSettingsBackend backend;
  return settings_server_start(backend, config_store());
}

} // namespace ps5vol::host
