// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/cast_output_backend.hpp"

#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr const char *kConnectionNs =
    "urn:x-cast:com.google.cast.tp.connection";
constexpr const char *kReceiverNs = "urn:x-cast:com.google.cast.receiver";

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

} // namespace

CastOutputBackend::CastOutputBackend(std::unique_ptr<CastTransport> transport)
    : transport_(std::move(transport)) {}

OutputCapabilities CastOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = false;
  caps.builtin = true;
  return caps;
}

bool CastOutputBackend::configure(const OutputConfig &cfg) {
  OutputConfig resolved = cfg;
  if (resolved.port <= 0) resolved.port = 8009;
  const bool changed = !configured_ || config_.id != resolved.id ||
                       config_.ip != resolved.ip ||
                       config_.port != resolved.port;
  config_ = std::move(resolved);
  configured_ = true;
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

void CastOutputBackend::reset() {
  if (transport_) transport_->close();
  opened_ = false;
}

void CastOutputBackend::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void CastOutputBackend::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void CastOutputBackend::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState CastOutputBackend::state() const {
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

bool CastOutputBackend::send_text(const std::string &dest,
                                  const std::string &ns,
                                  const std::string &payload,
                                  std::string &error) {
  CastMessage message;
  message.source_id = "sender-0";
  message.destination_id = dest;
  message.namespace_id = ns;
  message.payload_type = 0;
  message.payload = payload;
  return transport_->send(message, 2000, error);
}

bool CastOutputBackend::ensure_connected(std::string &error) {
  if (opened_) return true;
  if (!configured_ || config_.ip.empty()) {
    error = "Cast device IP is not configured";
    return false;
  }
  if (!transport_->connect(config_.ip, config_.port, 2000, error)) return false;
  if (!send_text("receiver-0", kConnectionNs, "{\"type\":\"CONNECT\"}",
                 error)) {
    transport_->close();
    return false;
  }
  opened_ = true;
  return true;
}

bool CastOutputBackend::fetch_volume_level(int &volume_norm, int &mute,
                                           std::string &error) {
  if (!ensure_connected(error)) return false;
  const int request_id = request_id_++;
  const std::string payload =
      "{\"type\":\"GET_STATUS\",\"requestId\":" + std::to_string(request_id) +
      "}";
  if (!send_text("receiver-0", kReceiverNs, payload, error)) return false;
  for (int i = 0; i < 10; ++i) {
    CastMessage reply;
    if (!transport_->receive(reply, 2000, error)) return false;
    if (reply.namespace_id != kReceiverNs) continue;
    json::Value root;
    if (!json::parse(reply.payload, root, nullptr) || !root.is_object())
      continue;
    const json::Value *type = root.find("type");
    if (!type || !type->is_string() || type->string_value != "RECEIVER_STATUS")
      continue;
    int reply_id = -1;
    const json::Value *rid = root.find("requestId");
    if (!rid || !json::to_int(*rid, reply_id) || reply_id != request_id)
      continue;
    const json::Value *status = root.find("status");
    const json::Value *volume =
        status && status->is_object() ? status->find("volume") : nullptr;
    if (!volume || !volume->is_object()) continue;
    double level = 0.0;
    int mute_value = 0;
    const json::Value *level_v = volume->find("level");
    const json::Value *muted_v = volume->find("muted");
    if (!level_v || !json::to_double(*level_v, level)) continue;
    if (muted_v && !json::to_mute(*muted_v, mute_value)) continue;
    volume_norm = static_cast<int>(
        std::lround(std::max(0.0, std::min(1.0, level)) * 100.0));
    mute = mute_value ? 1 : 0;
    return true;
  }
  error = "Cast receiver status missing";
  return false;
}

bool CastOutputBackend::request_status(std::string &error) {
  int norm = -1, mute = -1;
  if (!fetch_volume_level(norm, mute, error)) return false;
  const int64_t now = monotonic_ms();
  volume_ = norm;
  mute_ = mute;
  last_sync_ms_ = now;
  last_attempt_ms_ = now;
  synced_ = true;
  return true;
}

bool CastOutputBackend::open() {
  if (!configured_ || config_.ip.empty()) return false;
  std::string error;
  if (!ensure_connected(error)) {
    set_error(error);
    reset();
    return false;
  }
  return true;
}

bool CastOutputBackend::sync() {
  last_attempt_ms_ = monotonic_ms();
  std::string error;
  if (!request_status(error)) {
    set_error(error);
    reset();
    return false;
  }
  return true;
}

bool CastOutputBackend::set_volume_request(int target_norm, int target_mute,
                                           std::string &error) {
  if (!ensure_connected(error)) return false;
  char level[16];
  std::snprintf(level, sizeof(level), "%.3f",
                static_cast<double>(std::max(0, std::min(100, target_norm))) /
                    100.0);
  std::string volume = "{\"level\":" + std::string(level);
  if (target_mute >= 0)
    volume += std::string(",\"muted\":") + (target_mute ? "true" : "false");
  volume += "}";
  const std::string payload = "{\"type\":\"SET_VOLUME\",\"requestId\":" +
                              std::to_string(request_id_++) +
                              ",\"volume\":" + volume + "}";
  return send_text("receiver-0", kReceiverNs, payload, error);
}

void CastOutputBackend::volume_up(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ + step));
  std::string error;
  if (!set_volume_request(target, 0, error)) {
    set_error(error);
    reset();
    return;
  }
  volume_ = target;
  mute_ = 0;
  last_sync_ms_ = monotonic_ms();
}

void CastOutputBackend::volume_down(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ - step));
  std::string error;
  if (!set_volume_request(target, 0, error)) {
    set_error(error);
    reset();
    return;
  }
  volume_ = target;
  mute_ = 0;
  last_sync_ms_ = monotonic_ms();
}

void CastOutputBackend::toggle_mute(int64_t now_ms) {
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync()) return;
  }
  const int target = mute_ ? 0 : 1;
  std::string error;
  if (!set_volume_request(volume_, target, error)) {
    set_error(error);
    reset();
    return;
  }
  mute_ = target;
  last_sync_ms_ = monotonic_ms();
}

} // namespace ps5vol::host
