// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/lg_output_backend.hpp"

#include <time.h>

#include <algorithm>
#include <string>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

std::string json_string(const std::string &value) {
  std::string out = "\"";
  for (const char c : value) {
    if (c == '"' || c == '\\') out.push_back('\\');
    if (c == '\r' || c == '\n') continue;
    out.push_back(c);
  }
  out.push_back('"');
  return out;
}

} // namespace

OutputCapabilities LgWebosOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

bool LgWebosOutputBackend::configure(const OutputConfig &cfg) {
  const bool changed = !configured_ || config_.id != cfg.id ||
                       config_.ip != cfg.ip || config_.port != cfg.port ||
                       config_.scheme != cfg.scheme ||
                       config_.options != cfg.options;
  config_ = cfg;
  configured_ = true;
  if (config_.port <= 0) {
    port_ = 3001;
    secure_ = true;
  } else {
    port_ = config_.port;
    secure_ = config_.scheme == "https" || config_.scheme == "wss";
  }
  if (changed) {
    reset();
    volume_ = -1;
    mute_ = -1;
    synced_ = false;
    last_sync_ms_ = 0;
    last_attempt_ms_ = 0;
    last_error_.clear();
    last_error_ms_ = 0;
  }
  return changed;
}

void LgWebosOutputBackend::reset() {
  ws_.close();
  opened_ = false;
}

void LgWebosOutputBackend::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void LgWebosOutputBackend::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void LgWebosOutputBackend::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState LgWebosOutputBackend::state() const {
  OutputState out;
  out.volume = volume_;
  out.mute = mute_;
  out.synced = synced_;
  out.last_sync_ms = last_sync_ms_;
  out.last_attempt_ms = last_attempt_ms_;
  out.last_error = last_error_;
  out.last_error_ms = last_error_ms_;
  return out;
}

bool LgWebosOutputBackend::connect_endpoint(std::string &error) {
  if (ws_.connect(config_.ip, port_, secure_, "/", 2000, error)) return true;
  if (config_.port <= 0) {
    secure_ = !secure_;
    port_ = secure_ ? 3001 : 3000;
    return ws_.connect(config_.ip, port_, secure_, "/", 2000, error);
  }
  return false;
}

bool LgWebosOutputBackend::register_client(std::string &error) {
  const std::string key = config_.option("client_key");
  const std::string id = "register_" + std::to_string(next_id_++);
  const std::string msg =
      "{\"id\":" + json_string(id) +
      ",\"type\":\"register\",\"payload\":{\"forcePairing\":false,"
      "\"manifest\":{\"appVersion\":\"1.1\",\"manifestVersion\":1,"
      "\"permissions\":[\"CONTROL_AUDIO\",\"CONTROL_POWER\"],"
      "\"signatures\":[\"\"]},\"client-key\":" +
      json_string(key) + "}}";
  if (!ws_.send_text(msg, 2000, error)) return false;
  for (int i = 0; i < 10; ++i) {
    std::string text;
    if (!ws_.recv_text(text, 2000, error)) return false;
    json::Value root;
    if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
    const json::Value *id_v = root.find("id");
    const json::Value *type = root.find("type");
    if (!id_v || !id_v->is_string() || id_v->string_value != id) continue;
    if (!type || !type->is_string() || type->string_value != "response")
      continue;
    const json::Value *payload = root.find("payload");
    if (payload && payload->is_object()) {
      const json::Value *rv = payload->find("returnValue");
      int ok = 1;
      if (rv && json::to_mute(*rv, ok) && !ok) {
        error = "LG registration failed";
        return false;
      }
    }
    return true;
  }
  error = "LG register response timed out";
  return false;
}

bool LgWebosOutputBackend::ensure_connected(std::string &error) {
  if (ws_.is_open()) return true;
  if (!configured_ || config_.ip.empty()) {
    error = "LG TV IP is not configured";
    return false;
  }
  if (!connect_endpoint(error)) return false;
  return register_client(error);
}

bool LgWebosOutputBackend::open() {
  if (!configured_ || config_.ip.empty()) return false;
  std::string error;
  if (!ensure_connected(error)) {
    set_error(error);
    ws_.close();
    opened_ = false;
    return false;
  }
  opened_ = true;
  return true;
}

bool LgWebosOutputBackend::request(const char *uri,
                                   const std::string &payload_json,
                                   json::Value &response, std::string &error) {
  if (!ws_.is_open()) {
    error = "LG websocket not connected";
    return false;
  }
  const std::string id = "req_" + std::to_string(next_id_++);
  std::string msg = "{\"id\":" + json_string(id) + ",\"type\":\"request\"";
  if (uri && *uri) msg += ",\"uri\":" + json_string(uri);
  if (!payload_json.empty()) msg += ",\"payload\":" + payload_json;
  msg += "}";
  if (!ws_.send_text(msg, 2000, error)) return false;
  for (int i = 0; i < 20; ++i) {
    std::string text;
    if (!ws_.recv_text(text, 2000, error)) return false;
    json::Value root;
    if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
    const json::Value *id_v = root.find("id");
    if (id_v && id_v->is_string() && id_v->string_value != id) continue;
    const json::Value *type = root.find("type");
    if (type && type->is_string() && type->string_value == "response") {
      const json::Value *payload = root.find("payload");
      if (payload && payload->is_object()) {
        const json::Value *rv = payload->find("returnValue");
        int ok = 1;
        if (rv && json::to_mute(*rv, ok) && !ok) {
          error = "LG request failed";
          return false;
        }
      }
      response = std::move(root);
      return true;
    }
  }
  error = "LG request timed out";
  return false;
}

bool LgWebosOutputBackend::fetch_status(int &volume_norm, int &mute,
                                        std::string &error) {
  json::Value response;
  if (!request("ssap://audio/getVolume", "", response, error)) return false;
  const json::Value *payload = response.find("payload");
  if (!payload || !payload->is_object()) {
    error = "LG getVolume payload missing";
    return false;
  }
  int volume = 0, mute_value = 0;
  const json::Value *vol = payload->find("volume");
  const json::Value *muted = payload->find("muted");
  if (!vol || !json::to_int(*vol, volume) || !muted ||
      !json::to_mute(*muted, mute_value)) {
    error = "could not parse LG volume";
    return false;
  }
  volume_norm = std::max(0, std::min(100, volume));
  mute = mute_value ? 1 : 0;
  return true;
}

bool LgWebosOutputBackend::sync() {
  last_attempt_ms_ = monotonic_ms();
  int norm = -1, mute = -1;
  std::string error;
  if (!ensure_connected(error)) {
    set_error(error);
    reset();
    return false;
  }
  if (!fetch_status(norm, mute, error)) {
    set_error(error);
    reset();
    return false;
  }
  const int64_t now = monotonic_ms();
  volume_ = norm;
  mute_ = mute;
  last_sync_ms_ = now;
  last_attempt_ms_ = now;
  synced_ = true;
  return true;
}

bool LgWebosOutputBackend::write_volume(int target_norm, std::string &error) {
  json::Value response;
  const std::string payload =
      "{\"volume\":" + std::to_string(target_norm) + "}";
  return request("ssap://audio/setVolume", payload, response, error);
}

bool LgWebosOutputBackend::write_mute(int target, std::string &error) {
  json::Value response;
  const std::string payload =
      std::string("{\"mute\":") + (target ? "true" : "false") + "}";
  return request("ssap://audio/setMute", payload, response, error);
}

void LgWebosOutputBackend::volume_up(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ + step));
  std::string error;
  if (mute_ == 1) {
    if (!write_mute(0, error)) {
      set_error(error);
      reset();
      return;
    }
    mute_ = 0;
  }
  if (target == volume_) {
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!write_volume(target, error)) {
    set_error(error);
    reset();
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void LgWebosOutputBackend::volume_down(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ - step));
  std::string error;
  if (mute_ == 1) {
    if (!write_mute(0, error)) {
      set_error(error);
      reset();
      return;
    }
    mute_ = 0;
  }
  if (target == volume_) {
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!write_volume(target, error)) {
    set_error(error);
    reset();
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void LgWebosOutputBackend::toggle_mute(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int target = mute_ == 1 ? 0 : 1;
  std::string error;
  if (!write_mute(target, error)) {
    set_error(error);
    reset();
    return;
  }
  mute_ = target;
  last_sync_ms_ = monotonic_ms();
}

bool LgWebosOutputBackend::pair(const std::string &pin,
                                std::map<std::string, std::string> &credentials,
                                std::string &error) {
  (void)pin;
  if (!configured_ || config_.ip.empty()) {
    error = "LG TV IP is not configured";
    return false;
  }
  if (!connect_endpoint(error)) return false;
  const std::string id = "register_pair";
  const std::string msg =
      "{\"id\":\"register_pair\",\"type\":\"register\",\"payload\":{"
      "\"forcePairing\":false,\"manifest\":{\"appVersion\":\"1.1\","
      "\"manifestVersion\":1,\"permissions\":[\"CONTROL_AUDIO\"],"
      "\"signatures\":[\"\"]}}}";
  if (!ws_.send_text(msg, 2000, error)) return false;
  for (int i = 0; i < 10; ++i) {
    std::string text;
    if (!ws_.recv_text(text, 2000, error)) return false;
    json::Value root;
    if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
    const json::Value *type = root.find("type");
    if (!type || !type->is_string() || type->string_value != "response")
      continue;
    const json::Value *payload = root.find("payload");
    const json::Value *key =
        payload && payload->is_object() ? payload->find("client-key") : nullptr;
    if (!key || !key->is_string() || key->string_value.empty()) continue;
    credentials["client_key"] = key->string_value;
    config_.options["client_key"] = key->string_value;
    return true;
  }
  error = "LG did not return a client key";
  return false;
}

} // namespace ps5vol::host
