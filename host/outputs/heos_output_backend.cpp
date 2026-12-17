// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/heos_output_backend.hpp"

#include <cstdlib>
#include <string>

namespace ps5vol::host {

namespace {

std::string query_param(const std::string &message, const char *key) {
  const std::string needle = std::string(key) + "=";
  const size_t pos = message.find(needle);
  if (pos == std::string::npos) return "";
  const size_t start = pos + needle.size();
  const size_t end = message.find('&', start);
  return message.substr(start, end == std::string::npos ? end : end - start);
}

bool valid_pid(const std::string &pid) {
  if (pid.empty() || pid.size() > 32) return false;
  for (const unsigned char c : pid) {
    const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                    (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

} // namespace

bool HeosOutputBackend::configure(const OutputConfig &cfg) {
  const bool changed = TcpOutputBase::configure(cfg);
  if (changed) pid_.clear();
  return changed;
}

bool HeosOutputBackend::setup_connection(std::string &error) {
  if (!ensure_connected(error)) return false;
  pid_.clear();
  return ensure_pid(error);
}

bool HeosOutputBackend::command(const std::string &url,
                                const std::string &expected_command,
                                json::Value &response, std::string &error) {
  if (!ensure_connected(error)) return false;
  if (!socket_.write_text(url + "\r\n", 1500, error)) return false;
  for (int i = 0; i < 30; ++i) {
    std::string line;
    if (!socket_.read_line(line, 1500, error)) return false;
    if (line.empty()) continue;
    json::Value root;
    std::string parse_error;
    if (!json::parse(line, root, &parse_error) || !root.is_object()) continue;
    const json::Value *heos = root.find("heos");
    if (!heos || !heos->is_object()) continue;
    const json::Value *cmd = heos->find("command");
    if (!cmd || !cmd->is_string() || cmd->string_value != expected_command)
      continue;
    const json::Value *msg = heos->find("message");
    if (msg && msg->is_string() &&
        msg->string_value.find("command under process") != std::string::npos)
      continue;
    const json::Value *result = heos->find("result");
    if (result && result->is_string() && result->string_value != "success") {
      error =
          msg && msg->is_string() ? msg->string_value : "HEOS command failed";
      return false;
    }
    response = std::move(root);
    return true;
  }
  error = "HEOS command timed out";
  return false;
}

bool HeosOutputBackend::ensure_pid(std::string &error) {
  if (!pid_.empty()) return true;
  const std::string configured = config_.option("pid");
  if (!configured.empty()) {
    if (!valid_pid(configured)) {
      error = "invalid HEOS pid";
      return false;
    }
    pid_ = configured;
    return true;
  }
  json::Value response;
  if (!command("heos://player/get_players", "player/get_players", response,
               error))
    return false;
  const json::Value *payload = response.find("payload");
  if (!payload || !payload->is_array()) {
    error = "HEOS player list missing";
    return false;
  }
  const json::Value *first_pid = nullptr;
  for (const json::Value &player : payload->array) {
    if (!player.is_object()) continue;
    const json::Value *pid = player.find("pid");
    if (!first_pid) first_pid = pid;
    const json::Value *ip = player.find("ip");
    if (ip && ip->is_string() && ip->string_value == config_.ip) {
      first_pid = pid;
      break;
    }
  }
  if (!first_pid) {
    error = "no HEOS player found";
    return false;
  }
  int number = 0;
  if (json::to_int(*first_pid, number)) {
    pid_ = std::to_string(number);
  } else if (first_pid->is_string()) {
    pid_ = first_pid->string_value;
  }
  if (!valid_pid(pid_)) {
    error = "invalid HEOS pid";
    pid_.clear();
    return false;
  }
  return true;
}

bool HeosOutputBackend::fetch_volume(int &level, std::string &error) {
  if (!ensure_pid(error)) return false;
  json::Value response;
  if (!command("heos://player/get_volume?pid=" + pid_, "player/get_volume",
               response, error))
    return false;
  const json::Value *heos = response.find("heos");
  const json::Value *message = heos ? heos->find("message") : nullptr;
  std::string value = message && message->is_string()
                          ? query_param(message->string_value, "level")
                          : std::string();
  if (value.empty()) {
    if (const json::Value *payload = response.find("payload")) {
      if (payload->is_object()) {
        if (const json::Value *v = payload->find("level")) {
          if (json::to_int(*v, level)) return true;
        }
      }
    }
    error = "could not parse HEOS volume";
    return false;
  }
  char *end = nullptr;
  const long parsed = std::strtol(value.c_str(), &end, 10);
  if (!end || *end != '\0' || parsed < 0 || parsed > 100) {
    error = "could not parse HEOS volume";
    return false;
  }
  level = static_cast<int>(parsed);
  return true;
}

bool HeosOutputBackend::fetch_mute(int &mute, std::string &error) {
  if (!ensure_pid(error)) return false;
  json::Value response;
  if (!command("heos://player/get_mute?pid=" + pid_, "player/get_mute",
               response, error))
    return false;
  const json::Value *heos = response.find("heos");
  const json::Value *message = heos ? heos->find("message") : nullptr;
  std::string state = message && message->is_string()
                          ? query_param(message->string_value, "state")
                          : std::string();
  if (state.empty()) {
    if (const json::Value *payload = response.find("payload")) {
      if (payload->is_object()) {
        if (const json::Value *v = payload->find("state")) {
          if (v->is_string()) state = v->string_value;
        }
      }
    }
  }
  if (state == "on" || state == "true" || state == "1") {
    mute = 1;
    return true;
  }
  if (state == "off" || state == "false" || state == "0") {
    mute = 0;
    return true;
  }
  error = "could not parse HEOS mute";
  return false;
}

bool HeosOutputBackend::fetch_status(int &volume_norm, int &mute,
                                     std::string &error) {
  if (!fetch_volume(volume_norm, error)) return false;
  return fetch_mute(mute, error);
}

bool HeosOutputBackend::write_volume(int target_norm, std::string &error) {
  if (!ensure_pid(error)) return false;
  json::Value response;
  const std::string url = "heos://player/set_volume?pid=" + pid_ +
                          "&level=" + std::to_string(target_norm);
  return command(url, "player/set_volume", response, error);
}

bool HeosOutputBackend::write_mute(int target, std::string &error) {
  if (!ensure_pid(error)) return false;
  json::Value response;
  const std::string url = "heos://player/set_mute?pid=" + pid_ +
                          "&state=" + (target ? "on" : "off");
  return command(url, "player/set_mute", response, error);
}

} // namespace ps5vol::host
