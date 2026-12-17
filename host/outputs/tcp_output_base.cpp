// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/tcp_output_base.hpp"

#include <time.h>

#include <algorithm>
#include <utility>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

} // namespace

TcpOutputBase::TcpOutputBase(std::string id, std::string display_name,
                             int default_port)
    : default_port_(default_port), id_(std::move(id)),
      display_name_(std::move(display_name)) {}

OutputCapabilities TcpOutputBase::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

int TcpOutputBase::resolved_port() const {
  return config_.port > 0 ? config_.port : default_port_;
}

bool TcpOutputBase::configure(const OutputConfig &cfg) {
  OutputConfig resolved = cfg;
  if (resolved.port <= 0) resolved.port = default_port_;
  const bool endpoint_changed =
      !configured_ || config_.id != resolved.id || config_.ip != resolved.ip ||
      config_.port != resolved.port || config_.options != resolved.options;
  config_ = std::move(resolved);
  configured_ = true;
  if (endpoint_changed) {
    socket_.close();
    opened_ = false;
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

bool TcpOutputBase::ensure_connected(std::string &error) {
  if (socket_.is_open()) return true;
  if (!configured_ || config_.ip.empty()) {
    error = "IP is not configured";
    return false;
  }
  return socket_.connect(config_.ip, resolved_port(), 2000, error);
}

bool TcpOutputBase::open() {
  if (!configured_ || config_.ip.empty()) return false;
  std::string error;
  if (!setup_connection(error)) {
    socket_.close();
    opened_ = false;
    return false;
  }
  opened_ = true;
  return true;
}

void TcpOutputBase::reset() {
  socket_.close();
  opened_ = false;
}

void TcpOutputBase::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void TcpOutputBase::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void TcpOutputBase::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState TcpOutputBase::state() const {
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

bool TcpOutputBase::sync() {
  last_attempt_ms_ = monotonic_ms();
  int norm = -1;
  int mute = -1;
  std::string error;
  if (!fetch_status(norm, mute, error)) {
    last_attempt_ms_ = monotonic_ms();
    set_error(error);
    socket_.close();
    return false;
  }
  const int64_t now = monotonic_ms();
  volume_ = std::max(0, std::min(100, norm));
  mute_ = mute ? 1 : 0;
  last_attempt_ms_ = now;
  last_sync_ms_ = now;
  synced_ = true;
  return true;
}

bool TcpOutputBase::ensure_synced(int64_t now_ms) {
  if (synced_ && now_ms - last_sync_ms_ <= kSyncMaxAgeMs) return true;
  return sync();
}

void TcpOutputBase::volume_up(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  if (volume_ < 0) {
    set_error("volume state is unknown");
    return;
  }
  if (mute_ == 1) {
    std::string error;
    if (!write_mute(0, error)) {
      set_error(error);
      socket_.close();
      return;
    }
    mute_ = 0;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ + step));
  std::string error;
  if (!write_volume(target, error)) {
    set_error(error);
    socket_.close();
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void TcpOutputBase::volume_down(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  if (volume_ < 0) {
    set_error("volume state is unknown");
    return;
  }
  if (mute_ == 1) {
    std::string error;
    if (!write_mute(0, error)) {
      set_error(error);
      socket_.close();
      return;
    }
    mute_ = 0;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ - step));
  std::string error;
  if (!write_volume(target, error)) {
    set_error(error);
    socket_.close();
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void TcpOutputBase::toggle_mute(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  const int target = mute_ == 1 ? 0 : 1;
  std::string error;
  if (!write_mute(target, error)) {
    set_error(error);
    socket_.close();
    return;
  }
  mute_ = target;
  last_sync_ms_ = monotonic_ms();
}

} // namespace ps5vol::host
