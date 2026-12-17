// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/wiim_output_backend.hpp"

namespace ps5vol::host {

OutputCapabilities WiimOutputBackend::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = true;
  caps.supports_discovery = true;
  caps.builtin = true;
  return caps;
}

bool WiimOutputBackend::configure(const OutputConfig &cfg) {
  config_ = cfg;
  WiimConfig wiim;
  wiim.ip = cfg.ip;
  wiim.scheme = cfg.scheme;
  wiim.step = cfg.step;
  return client_.set_config(wiim);
}

void WiimOutputBackend::volume_up(int64_t now_ms) {
  /* WiimClient takes watcher tokens: 'D' is stick-up -> volume up. */
  client_.process_event('D', now_ms);
}

void WiimOutputBackend::volume_down(int64_t now_ms) {
  /* 'U' is stick-down -> volume down. */
  client_.process_event('U', now_ms);
}

void WiimOutputBackend::toggle_mute(int64_t now_ms) {
  client_.process_event('M', now_ms);
}

OutputState WiimOutputBackend::state() const {
  OutputState out;
  out.volume = client_.volume();
  out.mute = client_.mute();
  out.synced = client_.synced();
  out.last_sync_ms = client_.last_sync_ms();
  out.last_attempt_ms = client_.last_attempt_ms();
  out.last_error = client_.last_error();
  out.last_error_ms = client_.last_error_ms();
  return out;
}

} // namespace ps5vol::host
