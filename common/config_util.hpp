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
#include "pin_hash_util.hpp"
#include "settings_util.hpp"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace ps5vol::web {

constexpr size_t kConfigMaxBytes = 16384;

inline bool valid_output_id(const std::string &id) {
  if (id.empty() || id.size() > 64) return false;
  for (const unsigned char c : id) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                    c == '.' || c == ':';
    if (!ok) return false;
  }
  return true;
}

struct ConfigValues {
  std::string output; /* empty = legacy implicit "wiim" */
  std::string wiim_ip;
  int volume_step = 1;
  std::string wiim_scheme = "https";
  bool wiim_scheme_set = false;
  std::string control_modifier = "r3";
  std::string control_axis = "right_y";
  std::string settings_pin;      /* legacy plaintext PIN from old config.ini */
  std::string settings_pin_hash; /* salted PBKDF2 hash; preferred over legacy */

  bool has_pin() const {
    return !settings_pin_hash.empty() || !settings_pin.empty();
  }
};

inline bool verify_config_pin(const ConfigValues &cfg,
                              const std::string &supplied) {
  if (!cfg.settings_pin_hash.empty())
    return verify_pin_hash(cfg.settings_pin_hash, supplied);
  if (!cfg.settings_pin.empty())
    return constant_time_equal(supplied, cfg.settings_pin);
  return false;
}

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
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return ConfigReadStatus::Error;
  }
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
  bool seen_pin_hash = false;
  const auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\r';
  };
  size_t line_begin = 0;
  while (line_begin < text.size()) {
    const size_t nl = text.find('\n', line_begin);
    const size_t line_end = nl == std::string::npos ? text.size() : nl;
    const size_t next_begin = nl == std::string::npos ? text.size() : nl + 1;

    size_t a = line_begin;
    size_t b = line_end;
    while (a < b && is_space(text[a]))
      ++a;
    while (b > a && is_space(text[b - 1]))
      --b;
    line_begin = next_begin;
    if (a >= b || text[a] == '#' || text[a] == ';') continue;

    size_t eq = a;
    while (eq < b && text[eq] != '=')
      ++eq;
    if (eq >= b) continue;
    size_t ka = a, kb = eq;
    size_t va = eq + 1, vb = b;
    while (ka < kb && is_space(text[ka]))
      ++ka;
    while (kb > ka && is_space(text[kb - 1]))
      --kb;
    while (va < vb && is_space(text[va]))
      ++va;
    while (vb > va && is_space(text[vb - 1]))
      --vb;
    const size_t klen = kb - ka;
    const size_t vlen = vb - va;
    const auto key_is = [&](const char *name, size_t name_len) {
      return klen == name_len && text.compare(ka, klen, name) == 0;
    };
    if (key_is("output", 6)) {
      const std::string value(text, va, vlen);
      if (valid_output_id(value)) v.output = value;
    } else if (key_is("wiim_ip", 7)) {
      v.wiim_ip.assign(text, va, vlen);
    } else if (key_is("wiim_scheme", 11)) {
      if (vlen == 4 && text.compare(va, 4, "http") == 0) {
        v.wiim_scheme = "http";
        v.wiim_scheme_set = true;
      } else if (vlen == 5 && text.compare(va, 5, "https") == 0) {
        v.wiim_scheme = "https";
        v.wiim_scheme_set = true;
      }
    } else if (key_is("volume_step", 11) || key_is("step", 4)) {
      if (vlen == 0 || vlen > 2) continue;
      int step = 0;
      bool ok = true;
      for (size_t i = va; i < vb; ++i) {
        const char c = text[i];
        if (c < '0' || c > '9') {
          ok = false;
          break;
        }
        step = step * 10 + (c - '0');
      }
      if (ok && step >= 1 && step <= 20) v.volume_step = step;
    } else if (key_is("control_modifier", 16)) {
      const std::string value(text, va, vlen);
      const std::string canon = ps5vol::canonical_modifier(value);
      if (!canon.empty()) v.control_modifier = canon;
    } else if (key_is("control_axis", 12)) {
      const std::string value(text, va, vlen);
      const std::string axis = normalize_axis(value);
      if (!axis.empty()) v.control_axis = axis;
    } else if (key_is("settings_pin", 12)) {
      if (!seen_pin) {
        const std::string value(text, va, vlen);
        if (valid_pin(value)) {
          v.settings_pin = value;
          seen_pin = true;
        }
      }
    } else if (key_is("settings_pin_hash", 17)) {
      if (!seen_pin_hash) {
        const std::string value(text, va, vlen);
        if (is_valid_pin_hash(value)) {
          v.settings_pin_hash = value;
          seen_pin_hash = true;
        }
      }
    }
  }
  return v;
}

inline std::string render_config(const std::string &existing,
                                 const ConfigValues &v) {
  std::string out;
  bool have_output = false, have_ip = false, have_step = false;
  bool have_mod = false, have_axis = false;
  bool have_scheme = false;
  bool seen_any_pin = false;

  const auto canonical_line = [&](const std::string &key) -> std::string {
    if (key == "output")
      return v.output.empty() ? "" : "output=" + v.output + "\n";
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
      if (key == "output" || key == "wiim_ip" || key == "volume_step" ||
          key == "step" || key == "control_modifier" || key == "control_axis" ||
          key == "wiim_scheme" || key == "settings_pin" ||
          key == "settings_pin_hash") {
        if (key == "settings_pin" || key == "settings_pin_hash") {
          if (seen_any_pin) continue; /* drop duplicate managed key */
          seen_any_pin = true;
          if (!v.settings_pin_hash.empty())
            out += "settings_pin_hash=" + v.settings_pin_hash + "\n";
          else if (!v.settings_pin.empty())
            out += "settings_pin=" + v.settings_pin + "\n";
          continue;
        }
        bool *already = nullptr;
        if (key == "output")
          already = &have_output;
        else if (key == "wiim_ip")
          already = &have_ip;
        else if (key == "volume_step" || key == "step")
          already = &have_step;
        else if (key == "control_modifier")
          already = &have_mod;
        else if (key == "control_axis")
          already = &have_axis;
        else if (key == "wiim_scheme")
          already = &have_scheme;
        if (already && *already) continue; /* drop duplicate managed key */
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

  if (!have_output && !v.output.empty()) out += "output=" + v.output + "\n";
  if (!have_ip) out += "wiim_ip=" + v.wiim_ip + "\n";
  if (!have_step) out += "volume_step=" + std::to_string(v.volume_step) + "\n";
  if (!have_scheme) out += "wiim_scheme=" + v.wiim_scheme + "\n";
  if (!have_mod) out += "control_modifier=" + v.control_modifier + "\n";
  if (!have_axis) out += "control_axis=" + v.control_axis + "\n";
  if (!seen_any_pin && !v.settings_pin_hash.empty())
    out += "settings_pin_hash=" + v.settings_pin_hash + "\n";
  else if (!seen_any_pin && !v.settings_pin.empty())
    out += "settings_pin=" + v.settings_pin + "\n";

  return out;
}

} // namespace ps5vol::web
