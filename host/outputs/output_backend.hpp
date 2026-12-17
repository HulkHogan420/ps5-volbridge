// SPDX-License-Identifier: GPL-3.0-or-later
/* Stable host-side amplifier/output abstraction. Outputs translate normalized
 * volume up/down and mute-toggle actions into device-specific commands. */
#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace ps5vol::host {

struct OutputConfig {
  std::string id = "wiim";
  std::string ip;
  std::string scheme = "https";
  int port = 0;          /* 0 = backend/default port */
  std::string base_path; /* optional, backend-specific */
  int step = 1;
  std::map<std::string, std::string>
      options; /* per-output credentials/settings */

  std::string option(const char *key) const {
    const auto it = options.find(key);
    return it == options.end() ? std::string() : it->second;
  }
};

struct OutputState {
  int volume = -1; /* normalized 0..100, -1 when unknown */
  int mute = -1;   /* 0/1, -1 when unknown */
  bool synced = false;
  int64_t last_sync_ms = 0;
  int64_t last_attempt_ms = 0;
  std::string last_error;
  int64_t last_error_ms = 0;
};

struct OutputCapabilities {
  int volume_min = 0;
  int volume_max = 100;
  bool supports_mute = true;
  bool supports_discovery = true;
  bool builtin = true;
};

class OutputBackend {
public:
  virtual ~OutputBackend() = default;

  /* Stable identifier used in config.ini (`wiim`, future built-ins and
   * `custom:<id>` profiles). */
  virtual std::string id() const = 0;
  virtual std::string display_name() const = 0;
  virtual OutputCapabilities capabilities() const = 0;

  /* Applies configuration. Returns true when the endpoint changed and the
   * backend reset its connection/sync state. */
  virtual bool configure(const OutputConfig &cfg) = 0;
  virtual const OutputConfig &config() const = 0;

  virtual bool is_open() const = 0;
  virtual bool open() = 0;
  virtual void reset() = 0;
  virtual bool sync() = 0;

  /* Semantic actions from the normalized watcher protocol. */
  virtual void volume_up(int64_t now_ms) = 0;
  virtual void volume_down(int64_t now_ms) = 0;
  virtual void toggle_mute(int64_t now_ms) = 0;

  virtual void note_attempt(int64_t now_ms) = 0;
  virtual void mark_unsynced(int64_t now_ms) = 0;

  virtual OutputState state() const = 0;

  /* Optional pairing flow for devices that issue a token/client-key after a
   * local confirmation (TVs). On success fills credentials for storage. */
  virtual bool pair(const std::string &pin,
                    std::map<std::string, std::string> &credentials,
                    std::string &error) {
    (void)pin;
    (void)credentials;
    error = "pairing is not supported by this output";
    return false;
  }
  virtual bool pair_needs_pin() const { return false; }
  virtual bool pairing_supported() const { return false; }
};

} // namespace ps5vol::host
