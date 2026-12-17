// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/output_config.hpp"
#include "outputs/output_registry.hpp"

#include <cassert>
#include <cstdio>
#include <memory>
#include <string>

using namespace ps5vol::host;

namespace {

class FakeOutput final : public OutputBackend {
public:
  std::string id() const override { return "fake"; }
  std::string display_name() const override { return "Fake"; }
  OutputCapabilities capabilities() const override {
    OutputCapabilities caps;
    caps.supports_discovery = false;
    return caps;
  }
  bool configure(const OutputConfig &cfg) override {
    config_ = cfg;
    return true;
  }
  const OutputConfig &config() const override { return config_; }
  bool is_open() const override { return open_; }
  bool open() override {
    open_ = true;
    return true;
  }
  void reset() override { open_ = false; }
  bool sync() override { return true; }
  void volume_up(int64_t) override { ++events; }
  void volume_down(int64_t) override { ++events; }
  void toggle_mute(int64_t) override { ++events; }
  void note_attempt(int64_t) override {}
  void mark_unsynced(int64_t) override {}
  OutputState state() const override { return {}; }
  int events = 0;

private:
  OutputConfig config_;
  bool open_ = false;
};

} // namespace

int main() {
  OutputRegistry registry;
  assert(!registry.has("fake"));
  assert(!registry.create("fake"));
  assert(registry.list().empty());
  assert(std::string(OutputRegistry::default_id()) == "wiim");

  OutputCapabilities caps;
  caps.supports_discovery = false;
  caps.builtin = false;
  registry.register_output("fake", "Fake output", caps, false,
                           []() { return std::make_unique<FakeOutput>(); });
  assert(registry.has("fake"));
  auto output = registry.create("fake");
  assert(output && output->id() == "fake");
  assert(output->display_name() == "Fake");
  assert(!output->capabilities().supports_discovery);
  assert(!registry.list()[0].capabilities.builtin);

  OutputConfig cfg;
  cfg.id = "fake";
  cfg.ip = "192.168.1.50";
  cfg.scheme = "http";
  cfg.step = 3;
  assert(output->configure(cfg));
  assert(output->config().ip == "192.168.1.50");
  assert(output->open());
  output->volume_up(1);
  output->volume_down(2);
  output->toggle_mute(3);
  assert(static_cast<FakeOutput *>(output.get())->events == 3);

  const auto list = registry.list();
  assert(list.size() == 1);
  assert(list[0].id == "fake" && !list[0].builtin);

  // Registry replacement keeps a single entry for an ID.
  registry.register_output("fake", "Renamed", caps, false,
                           []() { return std::make_unique<FakeOutput>(); });
  assert(registry.list().size() == 1);
  assert(registry.list()[0].display_name == "Renamed");

  // Legacy config without output selects the WiiM backend; explicit output
  // IDs round-trip through the config parser.
  const auto legacy = ps5vol::web::parse_config_text(
      "wiim_ip=192.168.1.60\nwiim_scheme=https\nvolume_step=4\n");
  const OutputConfig legacy_cfg = output_config_from_values(legacy);
  assert(legacy_cfg.id == "wiim");
  assert(legacy_cfg.ip == "192.168.1.60");
  assert(legacy_cfg.scheme == "https");
  assert(legacy_cfg.step == 4);

  const auto explicit_cfg = ps5vol::web::parse_config_text(
      "output=custom:living-room\nwiim_ip=192.168.1.70\n");
  const OutputConfig explicit_out = output_config_from_values(explicit_cfg);
  assert(explicit_out.id == "custom:living-room");
  assert(explicit_out.ip == "192.168.1.70");
  assert(explicit_out.scheme.empty()); /* profile default applies */
  const auto explicit_http = ps5vol::web::parse_config_text(
      "output=custom:living-room\nwiim_ip=192.168.1.70\nwiim_scheme=http\n");
  assert(output_config_from_values(explicit_http).scheme.empty());
  const auto musiccast_cfg = ps5vol::web::parse_config_text(
      "output=musiccast\nwiim_ip=192.168.1.71\nwiim_scheme=https\n");
  assert(output_config_from_values(musiccast_cfg).scheme.empty());

  OutputConfig current;
  current.id = "vizio";
  current.ip = "192.168.1.80";
  current.scheme = "https";
  current.port = 7345;
  current.step = 2;
  current.options = {{"auth_token", "old"}};
  OutputConfig next = current;
  next.port = 0; /* 0 means "backend default"; resolved port stays valid */
  next.scheme.clear();
  assert(!output_config_differs(current, next));
  next = current;
  next.options = {{"auth_token", "new"}};
  assert(output_config_differs(current, next));
  next = current;
  next.step = 3;
  assert(output_config_differs(current, next));
  next = current;
  next.ip = "192.168.1.81";
  assert(output_config_differs(current, next));
  next = current;
  next.port = 9000;
  assert(output_config_differs(current, next));
  next = current;
  next.base_path = "/amp";
  assert(output_config_differs(current, next));

  // Discovery rules are stored with descriptors and can match by manufacturer,
  // model or name with case-insensitive substring patterns.
  ps5vol::discover::DiscoveryRule rule;
  rule.manufacturer.push_back("Yamaha");
  registry.register_output("fake", "Renamed", caps, false,
                           []() { return std::make_unique<FakeOutput>(); },
                           {rule});
  assert(registry.list().size() == 1);
  assert(registry.list()[0].discovery_rules.size() == 1);
  assert(ps5vol::discover::discovery_rule_matches(rule, "Yamaha Corporation",
                                                  "RX-V6A", "Living Room"));

  printf("output registry tests passed\n");
  return 0;
}
