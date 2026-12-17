// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Sonos output adapter using local UPnP RenderingControl SOAP. */
#pragma once

#include "outputs/http_transport.hpp"
#include "outputs/output_backend.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace ps5vol::host {

class SonosOutputBackend final : public OutputBackend {
public:
  explicit SonosOutputBackend(std::unique_ptr<HttpTransport> transport);

  std::string id() const override { return "sonos"; }
  std::string display_name() const override { return "Sonos"; }
  OutputCapabilities capabilities() const override;

  bool configure(const OutputConfig &cfg) override;
  const OutputConfig &config() const override { return config_; }

  bool is_open() const override { return opened_; }
  bool open() override;
  void reset() override;
  bool sync() override;

  void volume_up(int64_t now_ms) override;
  void volume_down(int64_t now_ms) override;
  void toggle_mute(int64_t now_ms) override;

  void note_attempt(int64_t now_ms) override;
  void mark_unsynced(int64_t now_ms) override;

  OutputState state() const override;

private:
  bool soap_request(const char *action, const std::string &params,
                    const char *soap_action, std::string &body,
                    std::string &error);
  bool fetch_status();
  bool ensure_synced(int64_t now_ms);
  bool set_mute(int target, int64_t now_ms);
  bool set_volume(int target, int64_t now_ms);
  std::string control_url() const;
  void set_error(const std::string &message);

  OutputConfig config_;
  std::unique_ptr<HttpTransport> transport_;
  bool configured_ = false;
  bool opened_ = false;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
