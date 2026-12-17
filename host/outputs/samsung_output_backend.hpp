// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Samsung Tizen TV WebSocket remote adapter. */
#pragma once

#include "outputs/output_backend.hpp"
#include "outputs/websocket_client.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace ps5vol::host {

class SamsungOutputBackend final : public OutputBackend {
public:
  SamsungOutputBackend() = default;
  ~SamsungOutputBackend() override = default;

  std::string id() const override { return "samsung"; }
  std::string display_name() const override { return "Samsung Tizen TV"; }
  OutputCapabilities capabilities() const override;

  bool configure(const OutputConfig &cfg) override;
  const OutputConfig &config() const override { return config_; }
  bool is_open() const override { return opened_ && ws_.is_open(); }
  bool open() override;
  void reset() override;
  bool sync() override;
  void volume_up(int64_t now_ms) override;
  void volume_down(int64_t now_ms) override;
  void toggle_mute(int64_t now_ms) override;
  void note_attempt(int64_t now_ms) override;
  void mark_unsynced(int64_t now_ms) override;
  OutputState state() const override;

  bool pairing_supported() const override { return true; }
  bool pair(const std::string &pin,
            std::map<std::string, std::string> &credentials,
            std::string &error) override;

private:
  bool ensure_connected(std::string &error);
  bool connect_endpoint(std::string &token_out, std::string &error);
  bool send_key(const char *key, std::string &error);
  void set_error(const std::string &message);
  std::string websocket_path(const std::string &token) const;

  OutputConfig config_;
  WebSocketClient ws_;
  bool configured_ = false;
  bool opened_ = false;
  bool secure_ = false;
  int port_ = 8001;
  std::string token_;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
