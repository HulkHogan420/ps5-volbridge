// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/output_registry.hpp"

#include "discover.hpp"
#include "outputs/bluos_output_backend.hpp"
#include "outputs/bravia_output_backend.hpp"
#include "outputs/cast_output_backend.hpp"
#include "outputs/denon_output_backend.hpp"
#include "outputs/heos_output_backend.hpp"
#include "outputs/homeassistant_output_backend.hpp"
#include "outputs/lg_output_backend.hpp"
#include "outputs/musiccast_output_backend.hpp"
#include "outputs/onkyo_output_backend.hpp"
#include "outputs/output_loader.hpp"
#include "outputs/panasonic_output_backend.hpp"
#include "outputs/philips_output_backend.hpp"
#include "outputs/profile_factory.hpp"
#include "outputs/profile_store.hpp"
#include "outputs/roku_output_backend.hpp"
#include "outputs/samsung_output_backend.hpp"
#include "outputs/sonos_output_backend.hpp"
#include "outputs/upnp_output_backend.hpp"
#include "outputs/vizio_output_backend.hpp"
#include "outputs/wiim_output_backend.hpp"

#include <onion/log.h>

#include <memory>
#include <string>
#include <utility>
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

OutputCapabilities caps_for(bool supports_discovery = true) {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = supports_discovery;
  caps.builtin = true;
  return caps;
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

  registry.register_output("musiccast", "Yamaha MusicCast", caps_for(), true,
                           []() {
                             return std::make_unique<MusicCastOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {manufacturer_rule({"Yamaha"}),
                            model_rule({"MusicCast"}),
                            name_rule({"MusicCast"})});

  registry.register_output("sonos", "Sonos", caps_for(), true,
                           []() {
                             return std::make_unique<SonosOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {manufacturer_rule({"Sonos"}), model_rule({"Sonos"}),
                            name_rule({"Sonos"})});

  registry.register_output("bluos", "BluOS (Bluesound / NAD)", caps_for(), true,
                           []() {
                             return std::make_unique<BluosOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {manufacturer_rule({"BluOS", "Bluesound", "NAD"}),
                            model_rule({"Bluesound", "NAD"})});

  registry.register_output(
      "denon", "Denon / Marantz AVR", caps_for(), true,
      []() { return std::make_unique<DenonOutputBackend>(); },
      {manufacturer_rule({"Denon", "Marantz"})});

  registry.register_output(
      "heos", "HEOS (Denon / Marantz)", caps_for(), true,
      []() { return std::make_unique<HeosOutputBackend>(); },
      {manufacturer_rule({"HEOS", "Denon", "Marantz"})}, {"pid"}, false);

  registry.register_output(
      "onkyo", "Onkyo / Pioneer / Integra (eISCP)", caps_for(), true,
      []() { return std::make_unique<OnkyoOutputBackend>(); },
      {manufacturer_rule({"Onkyo", "Pioneer", "Integra"})});

  registry.register_output("roku_tv", "Roku TV (ECP)", caps_for(), true,
                           []() {
                             return std::make_unique<RokuOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {model_rule({"Roku"}), name_rule({"Roku"})});

  registry.register_output(
      "bravia", "Sony Bravia", caps_for(), true,
      []() {
        return std::make_unique<BraviaOutputBackend>(
            create_platform_http_transport());
      },
      {manufacturer_rule({"Sony"}), model_rule({"BRAVIA"}),
       name_rule({"BRAVIA"})},
      {"psk"}, false);

  registry.register_output(
      "philips_js", "Philips TV (JointSpace)", caps_for(), true,
      []() {
        return std::make_unique<PhilipsOutputBackend>(
            create_platform_http_transport());
      },
      {manufacturer_rule({"Philips"})}, {"username", "password"}, false);

  registry.register_output(
      "upnp", "UPnP / DLNA Renderer", caps_for(), true, []() {
        return std::make_unique<UpnpRenderingOutputBackend>(
            create_platform_http_transport());
      });

  registry.register_output(
      "vizio", "Vizio SmartCast", caps_for(false), true,
      []() {
        return std::make_unique<VizioOutputBackend>(
            create_platform_http_transport());
      },
      {manufacturer_rule({"Vizio"})}, {"auth_token"}, true);

  registry.register_output("panasonic", "Panasonic VIERA", caps_for(), true,
                           []() {
                             return std::make_unique<PanasonicOutputBackend>(
                                 create_platform_http_transport());
                           },
                           {manufacturer_rule({"Panasonic"})});

  registry.register_output(
      "lg_webos", "LG webOS TV", caps_for(), true,
      []() { return std::make_unique<LgWebosOutputBackend>(); },
      {manufacturer_rule({"LG", "LG Electronics"})}, {"client_key"}, true);

  registry.register_output(
      "samsung", "Samsung Tizen TV", caps_for(), true,
      []() { return std::make_unique<SamsungOutputBackend>(); },
      {manufacturer_rule({"Samsung"})}, {"token"}, true);

  registry.register_output("cast", "Google Cast / Android TV", caps_for(false),
                           true, []() {
                             return std::make_unique<CastOutputBackend>(
                                 create_platform_cast_transport());
                           });

  registry.register_output(
      "homeassistant", "Home Assistant (REST)", caps_for(false), true,
      []() {
        return std::make_unique<HomeAssistantOutputBackend>(
            create_platform_http_transport());
      },
      {}, {"entity_id", "token"}, false);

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
