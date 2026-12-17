// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in WiiM/Linkplay output adapter, preserving the existing host client
 * behavior behind the neutral OutputBackend interface. */
#pragma once

#include "outputs/output_backend.hpp"
#include "wiim_client.hpp"

namespace ps5vol::host {

class WiimOutputBackend final : public OutputBackend {
public:
  std::string id() const override { return "wiim"; }
  std::string display_name() const override { return "WiiM"; }
  OutputCapabilities capabilities() const override;

  bool configure(const OutputConfig &cfg) override;
  const OutputConfig &config() const override { return config_; }

  bool is_open() const override { return client_.is_open(); }
  bool open() override { return client_.open(); }
  void reset() override { client_.reset_http(); }
  bool sync() override { return client_.sync_status(); }

  void volume_up(int64_t now_ms) override;
  void volume_down(int64_t now_ms) override;
  void toggle_mute(int64_t now_ms) override;

  void note_attempt(int64_t now_ms) override { client_.note_attempt(now_ms); }
  void mark_unsynced(int64_t now_ms) override { client_.mark_unsynced(now_ms); }

  OutputState state() const override;

private:
  OutputConfig config_;
  WiimClient client_;
};

} // namespace ps5vol::host
