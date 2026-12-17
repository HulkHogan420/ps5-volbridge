// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/roku_output_backend.hpp"

#include "discovery_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace ps5vol::host {

bool RokuOutputBackend::fetch_status(int &volume_norm, int &mute,
                                     std::string &error) {
  HttpResponse response;
  if (!request("GET", "/query/audio-device", {}, "", response, error))
    return false;
  std::string scope = response.body;
  const size_t global = scope.find("<global>");
  if (global != std::string::npos) {
    const size_t end = scope.find("</global>", global);
    scope = scope.substr(global, end == std::string::npos ? end : end - global);
  }
  const std::string volume_text = ps5vol::discover::xml_tag(scope, "volume");
  if (volume_text.empty()) {
    error = "Roku TV volume status unavailable";
    return false;
  }
  char *end = nullptr;
  const long volume = std::strtol(volume_text.c_str(), &end, 10);
  if (!end || *end != '\0' || volume < 0 || volume > 100) {
    error = "could not parse Roku TV volume";
    return false;
  }
  const std::string muted_text = ps5vol::discover::xml_tag(scope, "muted");
  if (muted_text != "true" && muted_text != "false" && muted_text != "1" &&
      muted_text != "0") {
    error = "could not parse Roku TV mute";
    return false;
  }
  volume_norm = static_cast<int>(volume);
  mute = (muted_text == "true" || muted_text == "1") ? 1 : 0;
  return true;
}

bool RokuOutputBackend::write_volume(int target_norm, std::string &error) {
  (void)target_norm;
  error = "Roku TV uses relative volume keys";
  return false;
}

bool RokuOutputBackend::write_relative_volume(int delta, std::string &error) {
  const char *path = delta >= 0 ? "/keypress/VolumeUp" : "/keypress/VolumeDown";
  const int count = std::max(1, std::min(20, delta < 0 ? -delta : delta));
  for (int i = 0; i < count; ++i) {
    HttpResponse response;
    if (!request("POST", path, {}, "", response, error)) return false;
  }
  return true;
}

bool RokuOutputBackend::write_mute(int target, std::string &error) {
  (void)target;
  HttpResponse response;
  return request("POST", "/keypress/VolumeMute", {}, "", response, error);
}

} // namespace ps5vol::host
