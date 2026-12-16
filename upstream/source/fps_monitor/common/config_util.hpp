// SPDX-License-Identifier: GPL-3.0-or-later
/* Configuration file parsing/rendering shared by the watcher, network worker,
 * settings server and host tests.
 *
 * Keeps comments, blank lines and unknown keys intact while replacing the
 * managed keys in place. All values are expected to be validated by the
 * caller (no newlines or control characters).
 */
#pragma once

#include "button_table.hpp"
#include "settings_util.hpp"

#include <cerrno>
#include <cstddef>
#include <fcntl.h>
#include <string>
#include <unistd.h>

namespace ps5vol::web {

constexpr size_t kConfigMaxBytes = 16384;

struct ConfigValues {
  std::string wiim_ip;
  int volume_step = 1;
  std::string wiim_scheme = "https";
  std::string control_modifier = "r3";
  std::string control_axis = "right_y";
  std::string settings_pin; /* empty = no PIN */
};

enum class ConfigReadStatus { Ok, Missing, Error, TooLarge };

/* Reads a config file up to kConfigMaxBytes. Missing is distinct from a read
 * error so callers do not overwrite an unreadable/oversized file with
 * defaults. */
inline ConfigReadStatus read_config_file(const std::string &path,
                                         std::string &out) {
  out.clear();
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return errno == ENOENT ? ConfigReadStatus::Missing
                           : ConfigReadStatus::Error;
  char buf[1024];
  for (;;) {
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      close(fd);
      out.clear();
      return ConfigReadStatus::Error;
    }
    if (n == 0) break;
    if (out.size() + (size_t)n > kConfigMaxBytes) {
      close(fd);
      out.clear();
      return ConfigReadStatus::TooLarge;
    }
    out.append(buf, (size_t)n);
  }
  close(fd);
  return ConfigReadStatus::Ok;
}

inline void trim_config_line(std::string &s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
    ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
    --b;
  s = s.substr(a, b - a);
}

inline ConfigValues parse_config_text(const std::string &text) {
  ConfigValues v;
  bool seen_pin = false;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    std::string line = text.substr(
        pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? text.size() : nl + 1;
    trim_config_line(line);
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string key = line.substr(0, eq);
    std::string value = line.substr(eq + 1);
    trim_config_line(key);
    trim_config_line(value);
    if (key == "wiim_ip") {
      v.wiim_ip = value;
    } else if (key == "wiim_scheme") {
      if (value == "http" || value == "https") v.wiim_scheme = value;
    } else if (key == "volume_step" || key == "step") {
      if (value.empty() || value.size() > 2) continue;
      int step = 0;
      bool ok = true;
      for (const char c : value) {
        if (c < '0' || c > '9') {
          ok = false;
          break;
        }
        step = step * 10 + (c - '0');
      }
      if (ok && step >= 1 && step <= 20) v.volume_step = step;
    } else if (key == "control_modifier") {
      const std::string canon = ps5vol::canonical_modifier(value);
      if (!canon.empty()) v.control_modifier = canon;
    } else if (key == "control_axis") {
      const std::string axis = normalize_axis(value);
      if (!axis.empty()) v.control_axis = axis;
    } else if (key == "settings_pin") {
      if (!seen_pin && valid_pin(value)) {
        v.settings_pin = value;
        seen_pin = true;
      }
    }
  }
  return v;
}

inline std::string render_config(const std::string &existing,
                                 const ConfigValues &v) {
  std::string out;
  bool have_ip = false, have_step = false, have_mod = false, have_axis = false;
  bool have_scheme = false, have_pin = false;
  bool seen_any_pin = false;

  const auto canonical_line = [&](const std::string &key) -> std::string {
    if (key == "wiim_ip") return "wiim_ip=" + v.wiim_ip + "\n";
    if (key == "volume_step" || key == "step")
      return "volume_step=" + std::to_string(v.volume_step) + "\n";
    if (key == "control_modifier")
      return "control_modifier=" + v.control_modifier + "\n";
    if (key == "control_axis") return "control_axis=" + v.control_axis + "\n";
    if (key == "wiim_scheme") return "wiim_scheme=" + v.wiim_scheme + "\n";
    return "";
  };

  size_t pos = 0;
  while (pos < existing.size()) {
    size_t nl = existing.find('\n', pos);
    const bool had_nl = nl != std::string::npos;
    std::string line =
        existing.substr(pos, had_nl ? nl - pos : std::string::npos);
    pos = had_nl ? nl + 1 : existing.size();

    const size_t eq = line.find('=');
    if (eq != std::string::npos) {
      std::string key = line.substr(0, eq);
      trim_config_line(key);
      if (key == "wiim_ip" || key == "volume_step" || key == "step" ||
          key == "control_modifier" || key == "control_axis" ||
          key == "wiim_scheme" || key == "settings_pin") {
        bool *already = nullptr;
        if (key == "wiim_ip")
          already = &have_ip;
        else if (key == "volume_step" || key == "step")
          already = &have_step;
        else if (key == "control_modifier")
          already = &have_mod;
        else if (key == "control_axis")
          already = &have_axis;
        else if (key == "wiim_scheme")
          already = &have_scheme;
        else if (key == "settings_pin")
          already = &have_pin;
        if (already && *already) continue; /* drop duplicate managed key */
        if (key == "settings_pin") {
          seen_any_pin = true;
          have_pin = true;
          if (!v.settings_pin.empty())
            out += "settings_pin=" + v.settings_pin + "\n";
          continue;
        }
        if (already) *already = true;
        out += canonical_line(key);
        continue;
      }
    }
    out += line;
    if (had_nl) out += '\n';
  }

  if (out.empty())
    out = "# PS5 Volume Bridge configuration\n";
  else if (out.back() != '\n')
    out += '\n';

  if (!have_ip) out += "wiim_ip=" + v.wiim_ip + "\n";
  if (!have_step) out += "volume_step=" + std::to_string(v.volume_step) + "\n";
  if (!have_scheme) out += "wiim_scheme=" + v.wiim_scheme + "\n";
  if (!have_mod) out += "control_modifier=" + v.control_modifier + "\n";
  if (!have_axis) out += "control_axis=" + v.control_axis + "\n";
  if (!have_pin && !seen_any_pin && !v.settings_pin.empty())
    out += "settings_pin=" + v.settings_pin + "\n";

  return out;
}

} // namespace ps5vol::web
