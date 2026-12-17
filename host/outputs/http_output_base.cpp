// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/http_output_base.hpp"

#include <time.h>

#include <algorithm>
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

HttpOutputBase::HttpOutputBase(std::unique_ptr<HttpTransport> transport,
                               std::string id, std::string display_name)
    : transport_(std::move(transport)), id_(std::move(id)),
      display_name_(std::move(display_name)) {}

OutputCapabilities HttpOutputBase::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

std::string HttpOutputBase::resolved_scheme() const {
  return config_.scheme.empty() ? default_scheme() : config_.scheme;
}

int HttpOutputBase::resolved_port() const {
  return config_.port > 0 ? config_.port : default_port();
}

std::string HttpOutputBase::base_url() const {
  const std::string scheme = resolved_scheme();
  const int port = resolved_port();
  std::string url = scheme + "://" + config_.ip;
  const int default_for_scheme = scheme == "https" ? 443 : 80;
  if (port != default_for_scheme) url += ":" + std::to_string(port);
  return url;
}

bool HttpOutputBase::configure(const OutputConfig &cfg) {
  OutputConfig resolved = cfg;
  if (resolved.scheme.empty()) resolved.scheme = default_scheme();
  /* Keep config_.port == 0 when the caller did not request an explicit port
     so fallback-port backends (Philips, UPnP) can still probe alternates. */
  const int old_port = resolved_port();
  const int new_port = resolved.port > 0 ? resolved.port : default_port();
  const bool endpoint_changed =
      !configured_ || config_.id != resolved.id || config_.ip != resolved.ip ||
      config_.scheme != resolved.scheme || old_port != new_port ||
      config_.base_path != resolved.base_path ||
      config_.options != resolved.options;
  config_ = std::move(resolved);
  configured_ = true;
  if (endpoint_changed) {
    opened_ = false;
    transport_->reset();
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

bool HttpOutputBase::open() {
  if (!configured_ || config_.ip.empty()) return false;
  opened_ = true;
  return true;
}

void HttpOutputBase::reset() {
  opened_ = false;
  transport_->reset();
}

void HttpOutputBase::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void HttpOutputBase::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void HttpOutputBase::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState HttpOutputBase::state() const {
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

bool HttpOutputBase::request_absolute(HttpRequest req, HttpResponse &response,
                                      std::string &error) {
  if (req.timeout_ms <= 0) req.timeout_ms = kRequestTimeoutMs;
  if (!transport_->request(req, response)) {
    error = response.error.empty() ? "request failed" : response.error;
    transport_->reset();
    return false;
  }
  if (!response.ok()) {
    error = "HTTP " + std::to_string(response.status);
    return false;
  }
  return true;
}

bool HttpOutputBase::request(
    const char *method, const std::string &path,
    const std::vector<std::pair<std::string, std::string>> &headers,
    const std::string &body, HttpResponse &response, std::string &error) {
  HttpRequest req;
  req.method = method;
  req.url = base_url() + path;
  req.headers = headers;
  req.body = body;
  req.timeout_ms = kRequestTimeoutMs;
  return request_absolute(req, response, error);
}

bool HttpOutputBase::sync() {
  last_attempt_ms_ = monotonic_ms();
  int norm = -1;
  int mute = -1;
  std::string error;
  if (!fetch_status(norm, mute, error)) {
    last_attempt_ms_ = monotonic_ms();
    set_error(error);
    transport_->reset();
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

bool HttpOutputBase::ensure_synced(int64_t now_ms) {
  if (synced_ && now_ms - last_sync_ms_ <= kSyncMaxAgeMs) return true;
  return sync();
}

void HttpOutputBase::volume_up(int64_t now_ms) {
  if (relative_volume()) {
    if (!synced_ || now_ms - last_sync_ms_ >= kSyncMaxAgeMs) {
      int norm = -1;
      int mute = -1;
      std::string sync_error;
      if (fetch_status(norm, mute, sync_error)) {
        volume_ = std::max(0, std::min(100, norm));
        mute_ = mute ? 1 : 0;
        synced_ = true;
        last_sync_ms_ = monotonic_ms();
      } else {
        set_error(sync_error);
      }
    }
    const int step = config_.step > 0 ? config_.step : 1;
    std::string error;
    if (mute_ == 1 && unmute_on_volume()) {
      if (!write_mute(0, error)) {
        set_error(error);
        return;
      }
      mute_ = 0;
    }
    if (!write_relative_volume(step, error)) {
      set_error(error);
      return;
    }
    if (volume_ >= 0) volume_ = std::min(100, volume_ + step);
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!ensure_synced(now_ms)) return;
  if (volume_ < 0) {
    set_error("volume state is unknown");
    return;
  }
  if (mute_ == 1 && unmute_on_volume()) {
    std::string error;
    if (!write_mute(0, error)) {
      set_error(error);
      return;
    }
    mute_ = 0;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ + step));
  std::string error;
  if (!write_volume(target, error)) {
    set_error(error);
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void HttpOutputBase::volume_down(int64_t now_ms) {
  if (relative_volume()) {
    if (!synced_ || now_ms - last_sync_ms_ >= kSyncMaxAgeMs) {
      int norm = -1;
      int mute = -1;
      std::string sync_error;
      if (fetch_status(norm, mute, sync_error)) {
        volume_ = std::max(0, std::min(100, norm));
        mute_ = mute ? 1 : 0;
        synced_ = true;
        last_sync_ms_ = monotonic_ms();
      } else {
        set_error(sync_error);
      }
    }
    const int step = config_.step > 0 ? config_.step : 1;
    std::string error;
    if (mute_ == 1 && unmute_on_volume()) {
      if (!write_mute(0, error)) {
        set_error(error);
        return;
      }
      mute_ = 0;
    }
    if (!write_relative_volume(-step, error)) {
      set_error(error);
      return;
    }
    if (volume_ >= 0) volume_ = std::max(0, volume_ - step);
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!ensure_synced(now_ms)) return;
  if (volume_ < 0) {
    set_error("volume state is unknown");
    return;
  }
  if (mute_ == 1 && unmute_on_volume()) {
    std::string error;
    if (!write_mute(0, error)) {
      set_error(error);
      return;
    }
    mute_ = 0;
  }
  const int step = config_.step > 0 ? config_.step : 1;
  const int target = std::max(0, std::min(100, volume_ - step));
  std::string error;
  if (!write_volume(target, error)) {
    set_error(error);
    return;
  }
  volume_ = target;
  last_sync_ms_ = monotonic_ms();
}

void HttpOutputBase::toggle_mute(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  const int target = mute_ == 1 ? 0 : 1;
  std::string error;
  if (!write_mute(target, error)) {
    set_error(error);
    return;
  }
  mute_ = target;
  last_sync_ms_ = monotonic_ms();
}

} // namespace ps5vol::host
