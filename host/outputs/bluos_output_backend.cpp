// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/bluos_output_backend.hpp"

#include "discovery_util.hpp"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <string>

namespace ps5vol::host {

namespace {

bool parse_int_attr(const std::string &text, int &out) {
  if (text.empty()) return false;
  char *end = nullptr;
  errno = 0;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (!end || *end != '\0' || errno == ERANGE || value < INT_MIN ||
      value > INT_MAX)
    return false;
  out = static_cast<int>(value);
  return true;
}

} // namespace

bool BluosOutputBackend::fetch_status(int &volume_norm, int &mute,
                                      std::string &error) {
  HttpResponse response;
  if (!request("GET", "/Status", {}, "", response, error)) return false;
  const std::string vol =
      ps5vol::discover::xml_attribute(response.body, "status", "volume");
  const std::string muted =
      ps5vol::discover::xml_attribute(response.body, "status", "mute");
  int volume = 0;
  int mute_value = 0;
  if (!parse_int_attr(vol, volume) || volume < 0 || volume > 100 ||
      !parse_int_attr(muted, mute_value)) {
    error = "could not parse BluOS status";
    return false;
  }
  volume_norm = volume;
  mute = mute_value != 0 ? 1 : 0;
  return true;
}

bool BluosOutputBackend::write_volume(int target_norm, std::string &error) {
  HttpResponse response;
  const std::string path =
      "/Volume?level=" + std::to_string(target_norm) + "&tell_slaves=0";
  return request("GET", path, {}, "", response, error);
}

bool BluosOutputBackend::write_mute(int target, std::string &error) {
  HttpResponse response;
  const std::string path =
      "/Volume?mute=" + std::string(target ? "1" : "0") + "&tell_slaves=0";
  return request("GET", path, {}, "", response, error);
}

} // namespace ps5vol::host
