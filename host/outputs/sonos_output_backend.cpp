// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/sonos_output_backend.hpp"

#include "discovery_util.hpp"

#include <time.h>

#include <cstdlib>
#include <string>
#include <utility>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int kRequestTimeoutMs = 2000;
constexpr const char *kService =
    "urn:schemas-upnp-org:service:RenderingControl:1";
constexpr const char *kControlPath = "/MediaRenderer/RenderingControl/Control";

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

bool parse_int_exact(const std::string &text, int &out) {
  if (text.empty()) return false;
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (!end || *end != '\0' || value < 0 || value > 100) return false;
  out = static_cast<int>(value);
  return true;
}

std::string soap_envelope(const char *action, const std::string &params) {
  const std::string verb(action);
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
         "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         "<s:Body><u:" +
         verb + " xmlns:u=\"" + kService + "\">" + params + "</u:" + verb +
         "></s:Body></s:Envelope>";
}

} // namespace

SonosOutputBackend::SonosOutputBackend(std::unique_ptr<HttpTransport> transport)
    : transport_(std::move(transport)) {}

OutputCapabilities SonosOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

bool SonosOutputBackend::configure(const OutputConfig &cfg) {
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

bool SonosOutputBackend::open() {
  if (!configured_ || config_.ip.empty()) return false;
  opened_ = true;
  return true;
}

void SonosOutputBackend::reset() {
  opened_ = false;
  transport_->reset();
}

void SonosOutputBackend::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void SonosOutputBackend::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void SonosOutputBackend::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

OutputState SonosOutputBackend::state() const {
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

std::string SonosOutputBackend::control_url() const {
  const std::string scheme = config_.scheme.empty() ? "http" : config_.scheme;
  int port = config_.port;
  if (port <= 0) port = 1400;
  std::string url = scheme + "://" + config_.ip + ":" + std::to_string(port);
  url += kControlPath;
  return url;
}

bool SonosOutputBackend::soap_request(const char *action,
                                      const std::string &params,
                                      const char *soap_action,
                                      std::string &body, std::string &error) {
  HttpRequest request;
  request.method = "POST";
  request.url = control_url();
  request.timeout_ms = kRequestTimeoutMs;
  request.headers.emplace_back("Content-Type", "text/xml; charset=\"utf-8\"");
  request.headers.emplace_back("SOAPACTION", std::string("\"") + kService +
                                                 "#" + soap_action + "\"");
  request.body = soap_envelope(action, params);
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

bool SonosOutputBackend::fetch_status() {
  last_attempt_ms_ = monotonic_ms();
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>";
  std::string body;
  std::string error;
  if (!soap_request("GetVolume", params, "GetVolume", body, error)) {
    set_error(error);
    return false;
  }
  int volume = 0;
  if (!parse_int_exact(ps5vol::discover::xml_tag(body, "CurrentVolume"),
                       volume)) {
    set_error("could not parse Sonos volume");
    return false;
  }
  if (!soap_request("GetMute", params, "GetMute", body, error)) {
    set_error(error);
    return false;
  }
  int mute = 0;
  if (!parse_int_exact(ps5vol::discover::xml_tag(body, "CurrentMute"), mute) ||
      mute > 1) {
    set_error("could not parse Sonos mute");
    return false;
  }
  const int64_t now = monotonic_ms();
  volume_ = volume;
  mute_ = mute;
  last_attempt_ms_ = now;
  last_sync_ms_ = now;
  synced_ = true;
  return true;
}

bool SonosOutputBackend::sync() {
  if (!configured_ || config_.ip.empty()) {
    set_error("Sonos IP is not configured");
    return false;
  }
  return fetch_status();
}

bool SonosOutputBackend::ensure_synced(int64_t now_ms) {
  if (synced_ && now_ms - last_sync_ms_ <= kSyncMaxAgeMs) return true;
  return sync();
}

bool SonosOutputBackend::set_mute(int target, int64_t now_ms) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredMute>" +
      std::string(target ? "1" : "0") + "</DesiredMute>";
  std::string body;
  std::string error;
  if (!soap_request("SetMute", params, "SetMute", body, error)) {
    set_error(error);
    return false;
  }
  mute_ = target ? 1 : 0;
  last_sync_ms_ = now_ms;
  return true;
}

bool SonosOutputBackend::set_volume(int target, int64_t now_ms) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredVolume>" +
      std::to_string(target) + "</DesiredVolume>";
  std::string body;
  std::string error;
  if (!soap_request("SetVolume", params, "SetVolume", body, error)) {
    set_error(error);
    return false;
  }
  volume_ = target;
  last_sync_ms_ = now_ms;
  return true;
}

void SonosOutputBackend::volume_up(int64_t now_ms) {
  const int step = config_.step > 0 ? config_.step : 1;
  if (!ensure_synced(now_ms)) return;
  int target = volume_ + step;
  if (target > 100) target = 100;
  if (mute_ && !set_mute(0, monotonic_ms())) return;
  if (target == volume_) return;
  (void)set_volume(target, monotonic_ms());
}

void SonosOutputBackend::volume_down(int64_t now_ms) {
  const int step = config_.step > 0 ? config_.step : 1;
  if (!ensure_synced(now_ms)) return;
  int target = volume_ - step;
  if (target < 0) target = 0;
  if (mute_ && !set_mute(0, monotonic_ms())) return;
  if (target == volume_) return;
  (void)set_volume(target, monotonic_ms());
}

void SonosOutputBackend::toggle_mute(int64_t now_ms) {
  if (!ensure_synced(now_ms)) return;
  (void)set_mute(mute_ ? 0 : 1, monotonic_ms());
}

} // namespace ps5vol::host
