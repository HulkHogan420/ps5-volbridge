// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in LG webOS TV SSAP WebSocket adapter. */
#pragma once

#include "json_value.hpp"
#include "outputs/output_backend.hpp"
#include "outputs/websocket_client.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace ps5vol::host {

class LgWebosOutputBackend final : public OutputBackend {
public:
  LgWebosOutputBackend() = default;
  ~LgWebosOutputBackend() override = default;

  std::string id() const override { return "lg_webos"; }
  std::string display_name() const override { return "LG webOS TV"; }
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
  bool connect_endpoint(std::string &error);
  bool register_client(std::string &error);
  bool request(const char *uri, const std::string &payload_json,
               json::Value &response, std::string &error);
  bool fetch_status(int &volume_norm, int &mute, std::string &error);
  bool write_volume(int target_norm, std::string &error);
  bool write_mute(int target, std::string &error);
  void set_error(const std::string &message);

  OutputConfig config_;
  WebSocketClient ws_;
  bool configured_ = false;
  bool opened_ = false;
  bool secure_ = false;
  int port_ = 3000;
  int next_id_ = 1;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
