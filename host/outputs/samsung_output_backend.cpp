// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/samsung_output_backend.hpp"

#include "encoding_util.hpp"
#include "json_value.hpp"

#include <time.h>

#include <algorithm>
#include <string>

namespace ps5vol::host {

namespace {

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

std::string url_query_escape(const std::string &in) {
  static const char *kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(in.size() * 3);
  for (const unsigned char c : in) {
    const bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                            c == '.' || c == '~';
    if (unreserved) {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0f]);
    }
  }
  return out;
}

} // namespace

OutputCapabilities SamsungOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

bool SamsungOutputBackend::configure(const OutputConfig &cfg) {
  const bool changed = !configured_ || config_.id != cfg.id ||
                       config_.ip != cfg.ip || config_.port != cfg.port ||
                       config_.scheme != cfg.scheme ||
                       config_.options != cfg.options;
  config_ = cfg;
  configured_ = true;
  if (config_.port <= 0) {
    port_ = 8001;
    secure_ = false;
  } else {
    port_ = config_.port;
    secure_ = config_.scheme == "https" || config_.scheme == "wss";
  }
  token_ = config_.option("token");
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

void SamsungOutputBackend::reset() {
  ws_.close();
  opened_ = false;
}

void SamsungOutputBackend::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void SamsungOutputBackend::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void SamsungOutputBackend::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState SamsungOutputBackend::state() const {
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

std::string
SamsungOutputBackend::websocket_path(const std::string &token) const {
  std::string path =
      "/api/v2/channels/samsung.remote.control?name=" +
      url_query_escape(ps5vol::base64_encode("PS5 Volume Bridge"));
  if (!token.empty()) path += "&token=" + url_query_escape(token);
  return path;
}

bool SamsungOutputBackend::connect_endpoint(std::string &token_out,
                                            std::string &error) {
  std::vector<std::pair<std::string, int>> endpoints;
  if (config_.port > 0) {
    endpoints.emplace_back(config_.scheme, config_.port);
  } else {
    endpoints = {{"http", 8001}, {"https", 8002}};
  }
  for (const auto &endpoint : endpoints) {
    secure_ = endpoint.first == "https" || endpoint.first == "wss";
    port_ = endpoint.second;
    token_ = config_.option("token");
    if (!ws_.connect(config_.ip, port_, secure_, websocket_path(token_), 2000,
                     error))
      continue;
    for (int i = 0; i < 10; ++i) {
      std::string text;
      if (!ws_.recv_text(text, 2000, error)) break;
      json::Value root;
      if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
      const json::Value *event = root.find("event");
      if (!event || !event->is_string()) continue;
      if (event->string_value == "ms.channel.unauthorized") {
        error = "Samsung TV rejected the remote connection";
        break;
      }
      if (event->string_value != "ms.channel.connect") continue;
      const json::Value *data = root.find("data");
      const json::Value *token =
          data && data->is_object() ? data->find("token") : nullptr;
      if (token && token->is_string())
        token_out = token->string_value;
      else
        token_out = token_;
      if (!token_out.empty()) {
        token_ = token_out;
        config_.options["token"] = token_out;
      }
      return true;
    }
    ws_.close();
  }
  if (error.empty()) error = "could not connect to Samsung TV";
  return false;
}

bool SamsungOutputBackend::ensure_connected(std::string &error) {
  if (ws_.is_open()) return true;
  if (!configured_ || config_.ip.empty()) {
    error = "Samsung TV IP is not configured";
    return false;
  }
  std::string token;
  return connect_endpoint(token, error);
}

bool SamsungOutputBackend::open() {
  if (!configured_ || config_.ip.empty()) return false;
  std::string error;
  if (!ensure_connected(error)) {
    set_error(error);
    opened_ = false;
    return false;
  }
  opened_ = true;
  return true;
}

bool SamsungOutputBackend::send_key(const char *key, std::string &error) {
  if (!ensure_connected(error)) return false;
  const std::string msg =
      "{\"method\":\"ms.remote.control\",\"params\":{\"Cmd\":\"Click\","
      "\"DataOfCmd\":\"" +
      std::string(key) +
      "\",\"Option\":\"false\",\"TypeOfRemote\":\"SendRemoteKey\"}}";
  return ws_.send_text(msg, 1500, error);
}

bool SamsungOutputBackend::sync() {
  last_attempt_ms_ = monotonic_ms();
  std::string error;
  if (!ensure_connected(error)) {
    set_error(error);
    reset();
    return false;
  }
  const int64_t now = monotonic_ms();
  last_sync_ms_ = now;
  last_attempt_ms_ = now;
  synced_ = true;
  return true;
}

void SamsungOutputBackend::volume_up(int64_t now_ms) {
  (void)now_ms;
  std::string error;
  const int count = std::max(1, std::min(20, config_.step));
  for (int i = 0; i < count; ++i) {
    if (!send_key("KEY_VOLUMEUP", error)) {
      set_error(error);
      reset();
      return;
    }
  }
  if (volume_ >= 0) volume_ = std::min(100, volume_ + count);
  if (mute_ == 1) mute_ = 0;
  last_sync_ms_ = monotonic_ms();
}

void SamsungOutputBackend::volume_down(int64_t now_ms) {
  (void)now_ms;
  std::string error;
  const int count = std::max(1, std::min(20, config_.step));
  for (int i = 0; i < count; ++i) {
    if (!send_key("KEY_VOLUMEDOWN", error)) {
      set_error(error);
      reset();
      return;
    }
  }
  if (volume_ >= 0) volume_ = std::max(0, volume_ - count);
  if (mute_ == 1) mute_ = 0;
  last_sync_ms_ = monotonic_ms();
}

void SamsungOutputBackend::toggle_mute(int64_t now_ms) {
  (void)now_ms;
  std::string error;
  if (!send_key("KEY_MUTE", error)) {
    set_error(error);
    reset();
    return;
  }
  if (mute_ == 0)
    mute_ = 1;
  else if (mute_ == 1)
    mute_ = 0;
  else
    mute_ = 1;
  last_sync_ms_ = monotonic_ms();
}

bool SamsungOutputBackend::pair(const std::string &pin,
                                std::map<std::string, std::string> &credentials,
                                std::string &error) {
  (void)pin;
  config_.options.erase("token");
  std::string token;
  if (!connect_endpoint(token, error)) return false;
  if (token.empty()) {
    error = "Samsung TV did not return a token";
    return false;
  }
  credentials["token"] = token;
  token_ = token;
  config_.options["token"] = token;
  return true;
}

} // namespace ps5vol::host
