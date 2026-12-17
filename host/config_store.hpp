// SPDX-License-Identifier: GPL-3.0-or-later
/* Cached config.ini access, atomic comment-preserving writes, legacy PIN
 * migration and the short-lived PIN verification cache. */
#pragma once

#include "config_util.hpp"

#include <pthread.h>

#include <string>

namespace ps5vol::host {

std::string config_path();

class ConfigStore {
public:
  ps5vol::web::ConfigReadStatus load(ps5vol::web::ConfigValues &out,
                                     bool allow_cached_stat = false);
  bool write(const std::string &ip, int step, const std::string &scheme,
             const std::string &modifier, const std::string &axis,
             const std::string &pin_hash, const std::string &output = "");
  bool write_values(const ps5vol::web::ConfigValues &values);
  void invalidate();
  void migrate_legacy_pin();
  bool hash_pin(const std::string &pin, std::string &out);
  bool verify_pin(const ps5vol::web::ConfigValues &cfg,
                  const std::string &supplied);

private:
  struct ConfigCache {
    bool valid = false;
    std::string path;
    bool have_stat = false;
    dev_t dev = 0;
    ino_t ino = 0;
    off_t size = 0;
    time_t mtime = 0;
    time_t ctime = 0;
    int64_t read_ms = 0;
    int64_t stat_ms = 0;
    ps5vol::web::ConfigReadStatus status =
        ps5vol::web::ConfigReadStatus::Missing;
    ps5vol::web::ConfigValues values;
  };
  struct PinVerifyCache {
    bool valid = false;
    std::string hash;
    std::string fingerprint;
    int64_t expires_ms = 0;
  };

  void clear_pin_verify_cache();
  bool write_values_locked(const ps5vol::web::ConfigValues &values);
  ConfigCache cache_;
  pthread_mutex_t cache_mu_ = PTHREAD_MUTEX_INITIALIZER;
  PinVerifyCache pin_cache_;
  pthread_mutex_t pin_cache_mu_ = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_t write_mu_ = PTHREAD_MUTEX_INITIALIZER;
};

ConfigStore &config_store();

} // namespace ps5vol::host
