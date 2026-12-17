// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/bravia_output_backend.hpp"

#include <algorithm>
#include <string>

namespace ps5vol::host {

int BraviaOutputBackend::to_device(int norm) const {
  if (max_volume_ <= min_volume_) return min_volume_;
  const long long range = static_cast<long long>(max_volume_) - min_volume_;
  return min_volume_ +
         static_cast<int>((static_cast<long long>(norm) * range + 50) / 100);
}

int BraviaOutputBackend::to_norm(int device) const {
  if (max_volume_ <= min_volume_) return 0;
  const long long range = static_cast<long long>(max_volume_) - min_volume_;
  long long offset = static_cast<long long>(device) - min_volume_;
  if (offset < 0) offset = 0;
  if (offset > range) offset = range;
  return static_cast<int>((offset * 100 + range / 2) / range);
}

bool BraviaOutputBackend::call(const char *method,
                               const std::string &params_json, int id,
                               json::Value &result, std::string &error) {
  const std::string body = "{\"method\":\"" + std::string(method) +
                           "\",\"id\":" + std::to_string(id) +
                           ",\"params\":" + params_json +
                           ",\"version\":\"1.0\"}";
  std::vector<std::pair<std::string, std::string>> headers;
  headers.emplace_back("Content-Type", "application/json");
  const std::string psk = config_.option("psk");
  if (!psk.empty()) headers.emplace_back("X-Auth-PSK", psk);
  HttpResponse response;
  if (!request("POST", "/sony/audio", headers, body, response, error))
    return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(response.body, root, &parse_error) || !root.is_object()) {
    error = "invalid Bravia JSON";
    return false;
  }
  if (const json::Value *err = root.find("error")) {
    int code = -1;
    if (err->is_object()) {
      if (const json::Value *cv = err->find("code"))
        (void)json::to_int(*cv, code);
    } else if (err->is_array() && !err->array.empty()) {
      (void)json::to_int(err->array[0], code);
    }
    error = "Bravia error " + std::to_string(code);
    return false;
  }
  const json::Value *res = root.find("result");
  if (!res) {
    error = "Bravia response missing result";
    return false;
  }
  result = *res;
  return true;
}

bool BraviaOutputBackend::fetch_status(int &volume_norm, int &mute,
                                       std::string &error) {
  json::Value result;
  if (!call("getVolumeInformation", "[]", 1, result, error)) return false;
  const json::Value *targets = &result;
  if (targets->is_array() && !targets->array.empty() &&
      targets->array[0].is_array())
    targets = &targets->array[0];
  if (!targets->is_array()) {
    error = "invalid Bravia volume info";
    return false;
  }
  const json::Value *chosen = nullptr;
  for (const json::Value &entry : targets->array) {
    if (!entry.is_object()) continue;
    const json::Value *target = entry.find("target");
    if (target && target->is_string() && target->string_value == "speaker") {
      chosen = &entry;
      break;
    }
    if (!chosen) chosen = &entry;
  }
  if (!chosen) {
    error = "Bravia volume info empty";
    return false;
  }
  int volume = 0, min_volume = 0, max_volume = 100, mute_value = 0;
  const json::Value *vol = chosen->find("volume");
  const json::Value *mute_v = chosen->find("mute");
  if (!vol || !json::to_int(*vol, volume) || !mute_v ||
      !json::to_mute(*mute_v, mute_value)) {
    error = "could not parse Bravia volume";
    return false;
  }
  if (const json::Value *v = chosen->find("minVolume"))
    (void)json::to_int(*v, min_volume);
  if (const json::Value *v = chosen->find("maxVolume"))
    (void)json::to_int(*v, max_volume);
  if (max_volume <= min_volume) {
    if (min_volume > 2147483647 - 100) {
      min_volume = 0;
      max_volume = 100;
    } else {
      max_volume = min_volume + 100;
    }
  }
  min_volume_ = min_volume;
  max_volume_ = max_volume;
  volume_norm = to_norm(volume);
  mute = mute_value ? 1 : 0;
  return true;
}

bool BraviaOutputBackend::write_volume(int target_norm, std::string &error) {
  const int device = to_device(target_norm);
  const std::string params = "[{\"volume\":\"" + std::to_string(device) +
                             "\",\"target\":\"speaker\"}]";
  json::Value result;
  return call("setAudioVolume", params, 2, result, error);
}

bool BraviaOutputBackend::write_mute(int target, std::string &error) {
  const std::string params =
      std::string("[{\"status\":") + (target ? "true" : "false") + "}]";
  json::Value result;
  return call("setAudioMute", params, 3, result, error);
}

} // namespace ps5vol::host
