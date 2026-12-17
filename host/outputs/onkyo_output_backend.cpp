// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/onkyo_output_backend.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

uint32_t read_be32(const unsigned char *p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

void append_be32(std::string &out, uint32_t value) {
  out.push_back(static_cast<char>((value >> 24) & 0xff));
  out.push_back(static_cast<char>((value >> 16) & 0xff));
  out.push_back(static_cast<char>((value >> 8) & 0xff));
  out.push_back(static_cast<char>(value & 0xff));
}

std::string strip_iscp(const std::string &raw) {
  size_t start = 0;
  const size_t bang = raw.find("!1");
  if (bang != std::string::npos) start = bang + 2;
  size_t end = raw.size();
  while (end > start) {
    const unsigned char c = static_cast<unsigned char>(raw[end - 1]);
    if (c == '\r' || c == '\n' || c == 0x1a || c == 0) {
      --end;
      continue;
    }
    break;
  }
  return raw.substr(start, end - start);
}

} // namespace

bool OnkyoOutputBackend::setup_connection(std::string &error) {
  return ensure_connected(error);
}

bool OnkyoOutputBackend::send_message(const std::string &command,
                                      const std::string &prefix,
                                      std::string &payload,
                                      std::string &error) {
  if (!ensure_connected(error)) return false;
  std::string data = "!1" + command + "\r";
  std::string packet = "ISCP";
  append_be32(packet, 16);
  append_be32(packet, static_cast<uint32_t>(data.size()));
  packet.push_back(0x01);
  packet.push_back(0);
  packet.push_back(0);
  packet.push_back(0);
  packet += data;
  if (!socket_.write_all(packet.data(), packet.size(), 1500, error))
    return false;
  for (int i = 0; i < 20; ++i) {
    unsigned char header[16] = {};
    if (!socket_.read_exact(header, sizeof(header), 1500, error)) return false;
    if (std::memcmp(header, "ISCP", 4) != 0) {
      error = "invalid eISCP packet";
      return false;
    }
    const uint32_t header_size = read_be32(header + 4);
    const uint32_t data_size = read_be32(header + 8);
    if (header_size < 16 || header_size > 4096 || data_size == 0 ||
        data_size > 4096) {
      error = "invalid eISCP framing";
      return false;
    }
    if (header_size > 16) {
      std::string extra(header_size - 16, '\0');
      if (!socket_.read_exact(&extra[0], extra.size(), 1500, error))
        return false;
    }
    std::string raw(data_size, '\0');
    if (!socket_.read_exact(&raw[0], raw.size(), 1500, error)) return false;
    const std::string message = strip_iscp(raw);
    if (message.size() >= prefix.size() &&
        message.compare(0, prefix.size(), prefix) == 0) {
      payload = message;
      return true;
    }
  }
  error = "unexpected eISCP response";
  return false;
}

bool OnkyoOutputBackend::fetch_status(int &volume_norm, int &mute,
                                      std::string &error) {
  std::string response;
  if (!send_message("MVLQSTN", "MVL", response, error)) return false;
  if (response.size() < 5) {
    error = "invalid Onkyo volume";
    return false;
  }
  const std::string hex = response.substr(3);
  char *end = nullptr;
  const long raw = std::strtol(hex.c_str(), &end, 16);
  if (!end || *end != '\0') {
    error = "invalid Onkyo volume";
    return false;
  }
  long normalized = raw > 100 ? (raw * 100 + 100) / 200 : raw;
  if (normalized < 0) normalized = 0;
  if (normalized > 100) normalized = 100;
  volume_norm = static_cast<int>(normalized);
  if (!send_message("AMTQSTN", "AMT", response, error)) return false;
  if (response == "AMT01")
    mute = 1;
  else if (response == "AMT00")
    mute = 0;
  else {
    error = "invalid Onkyo mute";
    return false;
  }
  return true;
}

bool OnkyoOutputBackend::write_volume(int target_norm, std::string &error) {
  char command[16];
  std::snprintf(command, sizeof(command), "MVL%02X",
                std::max(0, std::min(100, target_norm)));
  std::string response;
  return send_message(command, "MVL", response, error);
}

bool OnkyoOutputBackend::write_mute(int target, std::string &error) {
  const std::string command = target ? "AMT01" : "AMT00";
  std::string response;
  return send_message(command, "AMT", response, error);
}

} // namespace ps5vol::host
