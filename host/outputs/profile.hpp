// SPDX-License-Identifier: GPL-3.0-or-later
/* Declarative custom HTTP output profile schema (JSON, version 1). */
#pragma once

#include "discovery_util.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ps5vol::host {

constexpr size_t kOutputProfileMaxBytes = 32768;
constexpr size_t kOutputProfileMaxSteps = 4;
constexpr size_t kOutputProfileMaxHeaders = 8;
constexpr size_t kOutputProfileMaxBody = 4096;

bool valid_output_profile_id(const std::string &id);

struct ProfileRequestStep {
  std::string method = "GET";
  std::string path;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct ProfileValueParser {
  enum class Kind { None, Json, Regex };
  Kind kind = Kind::None;
  std::string expr;   /* JSON path (dot notation) or POSIX ERE pattern */
  double scale = 1.0; /* optional multiplier (e.g. 100 for 0..1 APIs) */
};

using ProfileDiscoveryRule = ps5vol::discover::DiscoveryRule;

struct OutputProfile {
  int schema = 1;
  std::string id;
  std::string name;
  std::string description;

  std::string default_scheme = "http";
  int default_port = 0;
  std::string base_path;

  int volume_min = 0;
  int volume_max = 100;
  bool unmute_on_volume = true;
  bool relative_volume = false; /* commands are relative keypress actions */

  ProfileRequestStep status;
  ProfileValueParser volume_parser;
  ProfileValueParser mute_parser;

  std::vector<ProfileRequestStep> volume_up;
  std::vector<ProfileRequestStep> volume_down;
  std::vector<ProfileRequestStep> mute_on;
  std::vector<ProfileRequestStep> mute_off;
  std::vector<ProfileRequestStep> mute_toggle;

  ProfileDiscoveryRule discovery;

  bool has_mute_commands() const {
    return (!mute_on.empty() && !mute_off.empty()) || !mute_toggle.empty();
  }
};

bool parse_output_profile_json(const std::string &text, OutputProfile &out,
                               std::string &error);

} // namespace ps5vol::host
