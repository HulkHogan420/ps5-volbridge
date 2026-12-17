// SPDX-License-Identifier: GPL-3.0-or-later
/* WiiM local HTTP/HTTPS client: bounded timeouts, self-signed HTTPS accept,
 * reconnect/sync and volume/mute command mapping. */
#pragma once

#include <cstdint>
#include <string>

namespace ps5vol::host {

struct WiimConfig {
  std::string ip;
  std::string scheme = "https";
  int step = 1;
};

class WiimClient {
public:
  /* Applies a new configuration and returns true when the endpoint changed
   * (which resets the HTTP connection and cached volume/mute sync state). */
  bool set_config(const WiimConfig &cfg);
  const WiimConfig &config() const { return cfg_; }
  bool has_config() const { return cfg_valid_; }

  bool is_open() const { return conn_ >= 0; }
  bool open();
  void reset_http();

  /* Refresh volume/mute from getPlayerStatus. */
  bool sync_status();

  /* Apply one watcher token ('U', 'D' or 'M') at the supplied monotonic time.
   */
  void process_event(char event, int64_t now_ms);

  void note_attempt(int64_t now_ms);
  void mark_unsynced(int64_t now_ms);

  int volume() const { return vol_; }
  int mute() const { return mute_; }
  bool synced() const { return synced_; }
  int64_t last_sync_ms() const { return last_sync_ms_; }
  int64_t last_attempt_ms() const { return last_attempt_ms_; }
  const char *last_error() const { return last_error_; }
  int64_t last_error_ms() const { return last_error_ms_; }

private:
  bool do_get(const char *command, char *body, size_t body_size, long *out_ms);
  bool send_command(const char *command, int64_t now_ms);
  void set_last_error(const char *fmt, ...);

  WiimConfig cfg_;
  bool cfg_valid_ = false;

  int net_mem_ = -1;
  int ssl_ctx_ = -1;
  int http_ctx_ = -1;
  int tmpl_ = -1;
  int conn_ = -1;
  bool net_inited_ = false;

  int vol_ = -1;
  int mute_ = -1;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  bool synced_ = false;
  char last_error_[160] = {};
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
