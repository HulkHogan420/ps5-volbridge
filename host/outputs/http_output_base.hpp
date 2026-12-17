// SPDX-License-Identifier: GPL-3.0-or-later
/* Shared HTTP backend state/error handling for built-in REST adapters. */
#pragma once

#include "outputs/http_transport.hpp"
#include "outputs/output_backend.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ps5vol::host {

class HttpOutputBase : public OutputBackend {
public:
  HttpOutputBase(std::unique_ptr<HttpTransport> transport, std::string id,
                 std::string display_name);
  ~HttpOutputBase() override = default;

  std::string id() const override { return id_; }
  std::string display_name() const override { return display_name_; }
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

protected:
  virtual std::string default_scheme() const { return "http"; }
  virtual int default_port() const { return 80; }
  virtual bool unmute_on_volume() const { return true; }
  virtual bool relative_volume() const { return false; }

  virtual bool fetch_status(int &volume_norm, int &mute,
                            std::string &error) = 0;
  virtual bool write_volume(int target_norm, std::string &error) = 0;
  virtual bool write_mute(int target, std::string &error) = 0;
  virtual bool write_relative_volume(int delta, std::string &error) {
    (void)delta;
    error = "relative volume is not supported";
    return false;
  }

  bool request(const char *method, const std::string &path,
               const std::vector<std::pair<std::string, std::string>> &headers,
               const std::string &body, HttpResponse &response,
               std::string &error);
  bool request_absolute(HttpRequest req, HttpResponse &response,
                        std::string &error);
  std::string base_url() const;
  std::string resolved_scheme() const;
  int resolved_port() const;
  void set_error(const std::string &message);
  bool ensure_synced(int64_t now_ms);

  OutputConfig config_;
  std::unique_ptr<HttpTransport> transport_;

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
