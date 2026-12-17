// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Yamaha MusicCast (Yamaha Extended Control) output adapter. */
#pragma once

#include "outputs/http_transport.hpp"
#include "outputs/output_backend.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace ps5vol::host {

class MusicCastOutputBackend final : public OutputBackend {
public:
  explicit MusicCastOutputBackend(std::unique_ptr<HttpTransport> transport);

  std::string id() const override { return "musiccast"; }
  std::string display_name() const override { return "Yamaha MusicCast"; }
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
  bool get_json(const std::string &path, std::string &body, std::string &error);
  bool get_device_json(const std::string &path, std::string &body,
                       std::string &error);
  void load_features();
  bool fetch_status();
  bool ensure_synced(int64_t now_ms);
  bool set_mute(int target, int64_t now_ms);
  void send_volume_delta(int delta, int64_t now_ms);
  int device_to_norm(int dev) const;
  int norm_to_device(int norm) const;
  std::string base_url() const;
  void set_error(const std::string &message);

  OutputConfig config_;
  std::unique_ptr<HttpTransport> transport_;
  bool configured_ = false;
  bool opened_ = false;
  bool features_loaded_ = false;
  int dev_min_ = 0;
  int dev_max_ = 100;
  int dev_step_ = 1;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
