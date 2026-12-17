// SPDX-License-Identifier: GPL-3.0-or-later
/* Cached controller-control config polling for the ShellUI watcher. */
#pragma once

#include "vol_watcher.hpp"

#include <sys/types.h>

#include <cstdint>
#include <ctime>
#include <string>

namespace ps5vol::watcher {

class ControlsCache {
public:
  explicit ControlsCache(const char *path);

  /* Reads modifier/axis from config.ini, caching parsed values and using
   * stat metadata to invalidate immediately after atomic saves. */
  ps5vol::Controls load();

private:
  std::string path_;
  bool valid_ = false;
  bool have_stat_ = false;
  dev_t dev_ = 0;
  ino_t ino_ = 0;
  off_t size_ = 0;
  time_t mtime_ = 0;
  time_t ctime_ = 0;
  int64_t read_ms_ = 0;
  ps5vol::Controls controls_;
};

} // namespace ps5vol::watcher
