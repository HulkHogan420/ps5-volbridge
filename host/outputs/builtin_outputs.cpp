// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/output_registry.hpp"

#include "discover.hpp"
#include "outputs/musiccast_output_backend.hpp"
#include "outputs/output_loader.hpp"
#include "outputs/profile_factory.hpp"
#include "outputs/profile_store.hpp"
#include "outputs/sonos_output_backend.hpp"
#include "outputs/wiim_output_backend.hpp"

#include <onion/log.h>

#include <memory>
#include <string>
#include <vector>

namespace ps5vol::host {

namespace {

using ps5vol::discover::DiscoveryRule;

DiscoveryRule manufacturer_rule(std::vector<std::string> patterns) {
  DiscoveryRule rule;
  rule.manufacturer = std::move(patterns);
  return rule;
}

DiscoveryRule model_rule(std::vector<std::string> patterns) {
  DiscoveryRule rule;
  rule.model = std::move(patterns);
  return rule;
}

DiscoveryRule name_rule(std::vector<std::string> patterns) {
  DiscoveryRule rule;
  rule.name = std::move(patterns);
  return rule;
}

void log_profile_errors(const std::vector<ProfileLoadError> &errors) {
  for (const ProfileLoadError &err : errors)
    LOG_WARN("ps5vol-out: profile %s rejected: %s", err.path.c_str(),
             err.error.c_str());
}

void register_profile_outputs(OutputRegistry &registry, const std::string &dir,
                              std::vector<ProfileLoadError> *out_errors) {
  std::vector<ProfileLoadError> local_errors;
  std::vector<ProfileLoadError> &errors =
      out_errors ? *out_errors : local_errors;
  errors.clear();
  const std::vector<OutputProfile> profiles = load_output_profiles(dir, errors);
  for (const OutputProfile &profile : profiles) {
    OutputCapabilities caps;
    caps.volume_min = 0;
    caps.volume_max = 100;
    caps.supports_mute = profile.has_mute_commands();
    caps.supports_discovery =
        ps5vol::discover::discovery_rule_has_patterns(profile.discovery);
    caps.builtin = false;
    std::vector<DiscoveryRule> rules;
    if (caps.supports_discovery) rules.push_back(profile.discovery);
    registry.register_output(
        "custom:" + profile.id, profile.name, caps, false,
        [profile]() { return create_platform_http_profile_output(profile); },
        rules);
  }
}

void reload_custom_profiles(OutputRegistry &registry, const std::string &dir,
                            std::vector<ProfileLoadError> *errors) {
  const std::vector<OutputDescriptor> existing = registry.list();
  for (const OutputDescriptor &desc : existing)
    if (!desc.builtin) registry.unregister_output(desc.id);
  register_profile_outputs(registry, dir, errors);
}

void register_builtin_outputs(OutputRegistry &registry) {
  WiimOutputBackend wiim;
  registry.register_output(
      wiim.id(), "WiiM / Linkplay", wiim.capabilities(), true,
      []() { return std::make_unique<WiimOutputBackend>(); },
      {manufacturer_rule({"Linkplay", "WiiM"}), model_rule({"WiiM"}),
       name_rule({"WiiM"})});

  OutputCapabilities musiccast_caps;
  musiccast_caps.volume_min = 0;
  musiccast_caps.volume_max = 100;
  musiccast_caps.supports_mute = true;
  musiccast_caps.supports_discovery = true;
  musiccast_caps.builtin = true;
  registry.register_output(
      "musiccast", "Yamaha MusicCast", musiccast_caps, true,
      []() {
        return std::make_unique<MusicCastOutputBackend>(
            create_platform_http_transport());
      },
      {manufacturer_rule({"Yamaha"}), model_rule({"MusicCast"}),
       name_rule({"MusicCast"})});

  OutputCapabilities sonos_caps;
  sonos_caps.volume_min = 0;
  sonos_caps.volume_max = 100;
  sonos_caps.supports_mute = true;
  sonos_caps.supports_discovery = true;
  sonos_caps.builtin = true;
  registry.register_output("sonos", "Sonos", sonos_caps, true,
                           []() {
                             return std::make_unique<SonosOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {manufacturer_rule({"Sonos"}), model_rule({"Sonos"}),
                            name_rule({"Sonos"})});

  std::vector<ProfileLoadError> errors;
  register_profile_outputs(registry, output_profiles_dir(), &errors);
  log_profile_errors(errors);
}

} // namespace

OutputRegistry &output_registry() {
  static OutputRegistry *registry = []() {
    auto *r = new OutputRegistry();
    register_builtin_outputs(*r);
    return r;
  }();
  return *registry;
}

void reload_output_profiles_from_disk(std::vector<ProfileLoadError> *errors) {
  std::vector<ProfileLoadError> local_errors;
  std::vector<ProfileLoadError> &errs = errors ? *errors : local_errors;
  reload_custom_profiles(output_registry(), output_profiles_dir(), &errs);
  log_profile_errors(errs);
  discovery_service().invalidate();
}

} // namespace ps5vol::host
