// SPDX-License-Identifier: GPL-3.0-or-later
/* Shared TCP backend state/error handling for line/binary receiver adapters. */
#pragma once

#include "outputs/output_backend.hpp"
#include "outputs/tcp_client.hpp"

#include <cstdint>
#include <string>

namespace ps5vol::host {

class TcpOutputBase : public OutputBackend {
public:
  TcpOutputBase(std::string id, std::string display_name, int default_port);
  ~TcpOutputBase() override = default;

  std::string id() const override { return id_; }
  std::string display_name() const override { return display_name_; }
  OutputCapabilities capabilities() const override;

  bool configure(const OutputConfig &cfg) override;
  const OutputConfig &config() const override { return config_; }

  bool is_open() const override { return opened_ && socket_.is_open(); }
  bool open() override;
  void reset() override;
  bool sync() override;

  void volume_up(int64_t now_ms) override;
  void volume_down(int64_t now_ms) override;
  void toggle_mute(int64_t now_ms) override;

  void note_attempt(int64_t now_ms) override;
  void mark_unsynced(int64_t now_ms) override;
  OutputState state() const override;

protected:
  virtual bool setup_connection(std::string &error) = 0;
  virtual bool fetch_status(int &volume_norm, int &mute,
                            std::string &error) = 0;
  virtual bool write_volume(int target_norm, std::string &error) = 0;
  virtual bool write_mute(int target, std::string &error) = 0;

  bool ensure_connected(std::string &error);
  int resolved_port() const;
  void set_error(const std::string &message);
  bool ensure_synced(int64_t now_ms);

  OutputConfig config_;
  TcpSocket socket_;
  int default_port_ = 80;

private:
  std::string id_;
  std::string display_name_;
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
