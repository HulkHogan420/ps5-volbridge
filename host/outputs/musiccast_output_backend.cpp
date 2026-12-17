// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/musiccast_output_backend.hpp"

#include "json_value.hpp"

#include <time.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int kRequestTimeoutMs = 2000;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

} // namespace

MusicCastOutputBackend::MusicCastOutputBackend(
    std::unique_ptr<HttpTransport> transport)
    : transport_(std::move(transport)) {}

OutputCapabilities MusicCastOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

bool MusicCastOutputBackend::configure(const OutputConfig &cfg) {
  OutputConfig resolved = cfg;
  if (resolved.scheme.empty()) resolved.scheme = "http";
  const bool endpoint_changed =
      !configured_ || config_.id != resolved.id || config_.ip != resolved.ip ||
      config_.scheme != resolved.scheme || config_.port != resolved.port;
  config_ = resolved;
  configured_ = true;
  if (endpoint_changed) {
    opened_ = false;
    transport_->reset();
    features_loaded_ = false;
    dev_min_ = 0;
    dev_max_ = 100;
    dev_step_ = 1;
    volume_ = -1;
    mute_ = -1;
    synced_ = false;
    last_sync_ms_ = 0;
    last_attempt_ms_ = 0;
    last_error_.clear();
    last_error_ms_ = 0;
  }
  return endpoint_changed;
}

bool MusicCastOutputBackend::open() {
  if (!configured_ || config_.ip.empty()) return false;
  opened_ = true;
  return true;
}

void MusicCastOutputBackend::reset() {
  opened_ = false;
  transport_->reset();
}

void MusicCastOutputBackend::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void MusicCastOutputBackend::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void MusicCastOutputBackend::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState MusicCastOutputBackend::state() const {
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

std::string MusicCastOutputBackend::base_url() const {
  const std::string scheme = config_.scheme.empty() ? "http" : config_.scheme;
  int port = config_.port;
  if (port <= 0) port = scheme == "https" ? 443 : 80;
  std::string url = scheme + "://" + config_.ip;
  if ((scheme == "http" && port != 80) || (scheme == "https" && port != 443))
    url += ":" + std::to_string(port);
  return url;
}

int MusicCastOutputBackend::device_to_norm(int dev) const {
  if (dev_max_ <= dev_min_) return 0;
  const long long range = static_cast<long long>(dev_max_) - dev_min_;
  long long offset = static_cast<long long>(dev) - dev_min_;
  if (offset <= 0) return 0;
  if (offset >= range) return 100;
  return static_cast<int>((offset * 100 + range / 2) / range);
}

int MusicCastOutputBackend::norm_to_device(int norm) const {
  if (dev_max_ <= dev_min_) return dev_min_;
  if (norm <= 0) return dev_min_;
  if (norm >= 100) return dev_max_;
  const long long range = static_cast<long long>(dev_max_) - dev_min_;
  long long dev = static_cast<long long>(dev_min_) +
                  (static_cast<long long>(norm) * range + 50) / 100;
  if (dev_step_ > 1) {
    const long long steps =
        (dev - dev_min_ + static_cast<long long>(dev_step_) / 2) / dev_step_;
    dev = static_cast<long long>(dev_min_) + steps * dev_step_;
  }
  if (dev < dev_min_) dev = dev_min_;
  if (dev > dev_max_) dev = dev_max_;
  return static_cast<int>(dev);
}

bool MusicCastOutputBackend::get_json(const std::string &path,
                                      std::string &body, std::string &error) {
  HttpRequest request;
  request.method = "GET";
  request.url = base_url() + path;
  request.timeout_ms = kRequestTimeoutMs;
  HttpResponse response;
  if (!transport_->request(request, response)) {
    error = response.error.empty() ? "request failed" : response.error;
    transport_->reset();
    return false;
  }
  if (!response.ok()) {
    error = "HTTP " + std::to_string(response.status);
    return false;
  }
  body = std::move(response.body);
  return true;
}

bool MusicCastOutputBackend::get_device_json(const std::string &path,
                                             std::string &body,
                                             std::string &error) {
  if (!get_json(path, body, error)) return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(body, root, &parse_error) || !root.is_object()) {
    error = "invalid JSON from MusicCast device";
    return false;
  }
  const json::Value *code_v = root.find("response_code");
  int code = -1;
  const bool has_code = code_v && json::to_int(*code_v, code);
  if (!has_code || code != 0) {
    error = "MusicCast error " + std::to_string(has_code ? code : -1);
    return false;
  }
  return true;
}

void MusicCastOutputBackend::load_features() {
  if (features_loaded_) return;
  std::string body;
  std::string error;
  if (!get_json("/YamahaExtendedControl/v1/system/getFeatures", body, error))
    return;
  json::Value root;
  if (!json::parse(body, root, nullptr) || !root.is_object()) return;
  const json::Value *code_v = root.find("response_code");
  int code = -1;
  if (!code_v || !json::to_int(*code_v, code) || code != 0) return;
  features_loaded_ = true;
  const json::Value *zones = root.find("zone");
  if (!zones || !zones->is_array()) return;
  for (const json::Value &zone : zones->array) {
    if (!zone.is_object()) continue;
    const json::Value *id = zone.find("id");
    if (!id || !id->is_string() || id->string_value != "main") continue;
    const json::Value *ranges = zone.find("range_step");
    if (!ranges || !ranges->is_array()) break;
    for (const json::Value &item : ranges->array) {
      if (!item.is_object()) continue;
      const json::Value *rid = item.find("id");
      if (!rid || !rid->is_string() || rid->string_value != "volume") continue;
      int min = 0, max = 100, step = 1;
      const json::Value *min_v = item.find("min");
      const json::Value *max_v = item.find("max");
      const json::Value *step_v = item.find("step");
      if (!min_v || !max_v || !json::to_int(*min_v, min) ||
          !json::to_int(*max_v, max) || max <= min ||
          static_cast<long long>(max) - min > 100000)
        break;
      if (step_v && json::to_int(*step_v, step) && step > 0 && step <= 100000)
        dev_step_ = step;
      dev_min_ = min;
      dev_max_ = max;
      break;
    }
  }
}

bool MusicCastOutputBackend::fetch_status() {
  last_attempt_ms_ = monotonic_ms();
  std::string body;
  std::string error;
  if (!get_device_json("/YamahaExtendedControl/v1/main/getStatus", body,
                       error)) {
    set_error(error);
    return false;
  }
  json::Value root;
  std::string parse_error;
  if (!json::parse(body, root, &parse_error) || !root.is_object()) {
    set_error("invalid MusicCast status");
    return false;
  }
  int dev = 0;
  const json::Value *vol_v = root.find("volume");
  if (!vol_v || !json::to_int(*vol_v, dev)) {
    set_error("could not parse MusicCast volume");
    return false;
  }
  int mute = 0;
  const json::Value *mute_v = root.find("mute");
  if (!mute_v || !json::to_mute(*mute_v, mute)) {
    set_error("could not parse MusicCast mute");
    return false;
  }
  if (dev < dev_min_) dev = dev_min_;
  if (dev > dev_max_) dev = dev_max_;
  const int64_t now = monotonic_ms();
  volume_ = device_to_norm(dev);
  mute_ = mute ? 1 : 0;
  last_attempt_ms_ = now;
  last_sync_ms_ = now;
  synced_ = true;
  return true;
}

bool MusicCastOutputBackend::sync() {
  if (!configured_ || config_.ip.empty()) {
    set_error("MusicCast IP is not configured");
    return false;
  }
  load_features();
  return fetch_status();
}

bool MusicCastOutputBackend::ensure_synced(int64_t now_ms) {
  if (synced_ && now_ms - last_sync_ms_ <= kSyncMaxAgeMs) return true;
  return sync();
}

bool MusicCastOutputBackend::set_mute(int target, int64_t now_ms) {
  std::string body;
  std::string error;
  const std::string path =
      std::string("/YamahaExtendedControl/v1/main/setMute?enable=") +
      (target ? "true" : "false");
  if (!get_device_json(path, body, error)) {
    set_error(error);
    return false;
  }
  mute_ = target ? 1 : 0;
  last_sync_ms_ = now_ms;
  return true;
}

void MusicCastOutputBackend::send_volume_delta(int delta, int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  int target_norm = volume_ + delta;
  if (target_norm < 0) target_norm = 0;
  if (target_norm > 100) target_norm = 100;
  if (mute_) {
    if (!set_mute(0, monotonic_ms())) return;
  }
  if (target_norm == volume_) return;
  const int target_dev = norm_to_device(target_norm);
  std::string body;
  std::string error;
  const std::string path = "/YamahaExtendedControl/v1/main/setVolume?volume=" +
                           std::to_string(target_dev);
  if (!get_device_json(path, body, error)) {
    set_error(error);
    return;
  }
  volume_ = device_to_norm(target_dev);
  last_sync_ms_ = monotonic_ms();
}

void MusicCastOutputBackend::volume_up(int64_t now_ms) {
  send_volume_delta(config_.step > 0 ? config_.step : 1, now_ms);
}

void MusicCastOutputBackend::volume_down(int64_t now_ms) {
  send_volume_delta(-(config_.step > 0 ? config_.step : 1), now_ms);
}

void MusicCastOutputBackend::toggle_mute(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  const int target = mute_ ? 0 : 1;
  if (set_mute(target, monotonic_ms())) last_sync_ms_ = monotonic_ms();
}

} // namespace ps5vol::host
