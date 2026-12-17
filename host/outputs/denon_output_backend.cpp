// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/denon_output_backend.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ps5vol::host {

bool DenonOutputBackend::setup_connection(std::string &error) {
  return ensure_connected(error);
}

void DenonOutputBackend::send_command(const std::string &command) {
  std::string error;
  (void)socket_.write_text(command + "\r", 1500, error);
}

bool DenonOutputBackend::query_line(const std::string &command,
                                    const std::string &prefix,
                                    std::string &line, std::string &error) {
  if (!ensure_connected(error)) return false;
  send_command(command);
  for (int i = 0; i < 15; ++i) {
    std::string got;
    if (!socket_.read_line(got, 1500, error)) return false;
    if (got.size() >= prefix.size() &&
        got.compare(0, prefix.size(), prefix) == 0) {
      line = got;
      return true;
    }
  }
  error = "unexpected response";
  return false;
}

bool DenonOutputBackend::fetch_status(int &volume_norm, int &mute,
                                      std::string &error) {
  std::string line;
  if (!query_line("MV?", "MV", line, error)) return false;
  if (line.rfind("MVMAX", 0) == 0) {
    if (!query_line("MV?", "MV", line, error)) return false;
  }
  if (line.size() <= 2) {
    error = "invalid Denon volume";
    return false;
  }
  const std::string value = line.substr(2);
  char *end = nullptr;
  long raw = std::strtol(value.c_str(), &end, 10);
  if (!end || *end != '\0') {
    error = "invalid Denon volume";
    return false;
  }
  if (value.size() >= 3) raw = (raw + 5) / 10;
  if (raw < 0) raw = 0;
  if (raw > 98) raw = 98;
  volume_norm = static_cast<int>((raw * 100 + 49) / 98);
  if (!query_line("MU?", "MU", line, error)) return false;
  if (line == "MUON")
    mute = 1;
  else if (line == "MUOFF")
    mute = 0;
  else {
    error = "invalid Denon mute";
    return false;
  }
  return true;
}

bool DenonOutputBackend::write_volume(int target_norm, std::string &error) {
  if (!ensure_connected(error)) return false;
  const int device = std::max(0, std::min(98, (target_norm * 98 + 50) / 100));
  char command[16];
  std::snprintf(command, sizeof(command), "MV%02d", device);
  send_command(command);
  std::string line;
  std::string ignored;
  (void)socket_.read_line(line, 150, ignored);
  return true;
}

bool DenonOutputBackend::write_mute(int target, std::string &error) {
  if (!ensure_connected(error)) return false;
  send_command(target ? "MUON" : "MUOFF");
  std::string line;
  std::string ignored;
  (void)socket_.read_line(line, 150, ignored);
  return true;
}

} // namespace ps5vol::host
