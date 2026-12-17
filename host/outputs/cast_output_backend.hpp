// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Google Cast receiver volume adapter (Chromecast / Google TV /
 * Android TV). */
#pragma once

#include "json_value.hpp"
#include "outputs/cast_transport.hpp"
#include "outputs/output_backend.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace ps5vol::host {

class CastOutputBackend final : public OutputBackend {
public:
  explicit CastOutputBackend(std::unique_ptr<CastTransport> transport);
  ~CastOutputBackend() override = default;

  std::string id() const override { return "cast"; }
  std::string display_name() const override {
    return "Google Cast / Android TV";
  }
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
  bool ensure_connected(std::string &error);
  bool send_text(const std::string &dest, const std::string &ns,
                 const std::string &payload, std::string &error);
  bool request_status(std::string &error);
  bool set_volume_request(int target_norm, int target_mute, std::string &error);
  void set_error(const std::string &message);
  bool fetch_volume_level(int &volume_norm, int &mute, std::string &error);

  OutputConfig config_;
  std::unique_ptr<CastTransport> transport_;
  bool configured_ = false;
  bool opened_ = false;
  int request_id_ = 1;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
