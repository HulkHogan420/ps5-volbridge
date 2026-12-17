// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/homeassistant_output_backend.hpp"

#include "json_util.hpp"
#include "json_value.hpp"

#include <cmath>
#include <cstdio>
#include <string>

namespace ps5vol::host {

namespace {

bool valid_entity_id(const std::string &id) {
  const size_t dot = id.find('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= id.size() ||
      id.find('.', dot + 1) != std::string::npos)
    return false;
  if (id.size() > 128) return false;
  for (const unsigned char c : id) {
    if (c == '.') continue;
    const bool ok =
        (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    if (!ok) return false;
  }
  return true;
}

} // namespace

OutputCapabilities HomeAssistantOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = false;
  caps.builtin = true;
  return caps;
}

std::string HomeAssistantOutputBackend::entity_id() const {
  std::string id = config_.option("entity_id");
  if (id.empty()) id = config_.option("entity");
  return id;
}

bool HomeAssistantOutputBackend::ha_request(const char *method,
                                            const std::string &path,
                                            const std::string &body,
                                            HttpResponse &response,
                                            std::string &error) {
  std::vector<std::pair<std::string, std::string>> headers;
  const std::string token = config_.option("token");
  headers.emplace_back("Content-Type", "application/json");
  if (!token.empty()) headers.emplace_back("Authorization", "Bearer " + token);
  return request(method, path, headers, body, response, error);
}

bool HomeAssistantOutputBackend::fetch_status(int &volume_norm, int &mute,
                                              std::string &error) {
  const std::string id = entity_id();
  if (id.empty()) {
    error = "Home Assistant entity_id option is not set";
    return false;
  }
  if (!valid_entity_id(id)) {
    error = "invalid Home Assistant entity_id";
    return false;
  }
  HttpResponse response;
  if (!ha_request("GET", "/api/states/" + id, "", response, error))
    return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(response.body, root, &parse_error) || !root.is_object()) {
    error = "invalid Home Assistant JSON";
    return false;
  }
  const json::Value *attributes = root.find("attributes");
  if (!attributes || !attributes->is_object()) {
    error = "Home Assistant state missing attributes";
    return false;
  }
  double level = 0.0;
  int muted = 0;
  const json::Value *level_v = attributes->find("volume_level");
  const json::Value *muted_v = attributes->find("is_volume_muted");
  if (!level_v || !json::to_double(*level_v, level) || !muted_v ||
      !json::to_mute(*muted_v, muted)) {
    error = "could not parse Home Assistant volume";
    return false;
  }
  if (level < 0.0) level = 0.0;
  if (level > 1.0) level = 1.0;
  volume_norm = static_cast<int>(std::lround(level * 100.0));
  mute = muted ? 1 : 0;
  return true;
}

bool HomeAssistantOutputBackend::write_volume(int target_norm,
                                              std::string &error) {
  const std::string id = entity_id();
  if (id.empty()) {
    error = "Home Assistant entity_id option is not set";
    return false;
  }
  if (!valid_entity_id(id)) {
    error = "invalid Home Assistant entity_id";
    return false;
  }
  char ratio[16];
  std::snprintf(ratio, sizeof(ratio), "%.3f",
                static_cast<double>(target_norm) / 100.0);
  const std::string body = "{\"entity_id\":\"" + ps5vol::json_escape(id) +
                           "\",\"volume_level\":" + ratio + "}";
  HttpResponse response;
  return ha_request("POST", "/api/services/media_player/volume_set", body,
                    response, error);
}

bool HomeAssistantOutputBackend::write_mute(int target, std::string &error) {
  const std::string id = entity_id();
  if (id.empty()) {
    error = "Home Assistant entity_id option is not set";
    return false;
  }
  if (!valid_entity_id(id)) {
    error = "invalid Home Assistant entity_id";
    return false;
  }
  const std::string body =
      "{\"entity_id\":\"" + ps5vol::json_escape(id) +
      "\",\"is_volume_muted\":" + (target ? "true" : "false") + "}";
  HttpResponse response;
  return ha_request("POST", "/api/services/media_player/volume_mute", body,
                    response, error);
}

} // namespace ps5vol::host
