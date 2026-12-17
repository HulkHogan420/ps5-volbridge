// SPDX-License-Identifier: GPL-3.0-or-later
#include "controls.hpp"

#include "config_util.hpp"

#include <sys/stat.h>
#include <time.h>

namespace ps5vol::watcher {

namespace {

constexpr int64_t kControlsCacheMs = 2500;

int64_t monotonic_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

} // namespace

ControlsCache::ControlsCache(const char *path) : path_(path ? path : "") {}

ps5vol::Controls ControlsCache::load() {
  ps5vol::Controls loaded;
  struct stat st {};
  const bool have_stat = stat(path_.c_str(), &st) == 0;
  const int64_t now = monotonic_ms();
  if (valid_ && have_stat_ == have_stat &&
      (!have_stat ||
       (dev_ == st.st_dev && ino_ == st.st_ino && size_ == st.st_size &&
        mtime_ == st.st_mtime && ctime_ == st.st_ctime)) &&
      now - read_ms_ < kControlsCacheMs) {
    return controls_;
  }

  std::string text;
  const ps5vol::web::ConfigReadStatus status =
      ps5vol::web::read_config_file(path_, text);
  if (status == ps5vol::web::ConfigReadStatus::Ok) {
    const ps5vol::web::ConfigValues values =
        ps5vol::web::parse_config_text(text);
    uint32_t mask = 0;
    if (ps5vol::modifier_mask(values.control_modifier, mask))
      loaded.modifier_mask = mask;
    if (values.control_axis == "left_y")
      loaded.axis = ps5vol::Axis::LeftY;
    else if (values.control_axis == "dpad")
      loaded.axis = ps5vol::Axis::Dpad;
    else
      loaded.axis = ps5vol::Axis::RightY;
  } else if ((status == ps5vol::web::ConfigReadStatus::Error ||
              status == ps5vol::web::ConfigReadStatus::TooLarge) &&
             valid_) {
    loaded = controls_;
  }
  valid_ = true;
  have_stat_ = have_stat;
  if (have_stat) {
    dev_ = st.st_dev;
    ino_ = st.st_ino;
    size_ = st.st_size;
    mtime_ = st.st_mtime;
    ctime_ = st.st_ctime;
  }
  read_ms_ = now;
  controls_ = loaded;
  return loaded;
}

} // namespace ps5vol::watcher
