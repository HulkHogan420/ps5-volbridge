// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/vizio_output_backend.hpp"

#include "json_util.hpp"
#include "json_value.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

namespace ps5vol::host {

namespace {

struct VizioPairingSession {
  std::string device_id;
  int pairing_req_token = 0;
  int challenge_type = 0;
};

struct VizioPairingState {
  std::mutex mu;
  std::map<std::string, VizioPairingSession> sessions;
};

VizioPairingState &pairing_state() {
  static VizioPairingState state;
  return state;
}

bool api_ok(const json::Value &root, std::string &error) {
  const json::Value *status = root.find("STATUS");
  if (!status || !status->is_object()) return true;
  const json::Value *result = status->find("RESULT");
  if (!result || !result->is_string()) return true;
  if (result->string_value == "success" || result->string_value == "SUCCESS")
    return true;
  error = "Vizio error: " + result->string_value;
  return false;
}

} // namespace

VizioOutputBackend::VizioOutputBackend(std::unique_ptr<HttpTransport> transport)
    : HttpOutputBase(std::move(transport), "vizio", "Vizio SmartCast") {}

std::string VizioOutputBackend::auth_header_value() const {
  std::string token = config_.option("auth_token");
  if (token.empty()) token = config_.option("token");
  return token;
}

bool VizioOutputBackend::api_request(const char *method,
                                     const std::string &path,
                                     const std::string &body,
                                     HttpResponse &response,
                                     std::string &error) {
  std::vector<std::pair<std::string, std::string>> headers;
  headers.emplace_back("Content-Type", "application/json");
  const std::string auth = auth_header_value();
  if (!auth.empty()) headers.emplace_back("AUTH", auth);
  return request(method, path, headers, body, response, error);
}

bool VizioOutputBackend::fetch_status(int &volume_norm, int &mute,
                                      std::string &error) {
  if (auth_header_value().empty()) {
    error = "Vizio pairing token not set";
    return false;
  }
  HttpResponse response;
  if (!api_request("GET", "/menu_native/dynamic/tv_settings/audio/volume", "",
                   response, error))
    return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(response.body, root, &parse_error) || !root.is_object() ||
      !api_ok(root, error)) {
    if (error.empty()) error = "invalid Vizio JSON";
    return false;
  }
  const json::Value *items = root.find("ITEMS");
  if (!items || !items->is_array() || items->array.empty()) {
    error = "Vizio volume response missing ITEMS";
    return false;
  }
  const json::Value *value =
      items->array[0].is_object() ? items->array[0].find("VALUE") : nullptr;
  int volume = -1;
  if (!value ||
      (!json::to_int(*value, volume) && !json::to_mute(*value, volume))) {
    error = "could not parse Vizio volume";
    return false;
  }
  if (volume < 0) volume = 0;
  if (volume > 100) volume = 100;
  volume_norm = volume;
  HttpResponse mute_response;
  std::string mute_error;
  if (!api_request("GET", "/menu_native/dynamic/tv_settings/audio/mute", "",
                   mute_response, mute_error)) {
    error = mute_error.empty() ? "could not query Vizio mute" : mute_error;
    return false;
  }
  json::Value mute_root;
  std::string mute_parse_error;
  if (!json::parse(mute_response.body, mute_root, &mute_parse_error) ||
      !mute_root.is_object() || !api_ok(mute_root, error)) {
    if (error.empty()) error = "invalid Vizio mute JSON";
    return false;
  }
  const json::Value *mute_items = mute_root.find("ITEMS");
  const json::Value *mute_value_v = nullptr;
  if (mute_items && mute_items->is_array() && !mute_items->array.empty() &&
      mute_items->array[0].is_object()) {
    mute_value_v = mute_items->array[0].find("VALUE");
  }
  int mute_value = 0;
  if (!mute_value_v || !json::to_mute(*mute_value_v, mute_value)) {
    error = "could not parse Vizio mute";
    return false;
  }
  mute = mute_value ? 1 : 0;
  return true;
}

bool VizioOutputBackend::write_volume(int target_norm, std::string &error) {
  (void)target_norm;
  error = "Vizio uses relative volume keys";
  return false;
}

bool VizioOutputBackend::write_relative_volume(int delta, std::string &error) {
  const int code = delta >= 0 ? 1 : 0; /* Volume Up / Volume Down */
  const int count = std::max(1, std::min(20, delta < 0 ? -delta : delta));
  for (int i = 0; i < count; ++i) {
    const std::string body =
        "{\"KEYLIST\":[{\"CODESET\":5,\"CODE\":" + std::to_string(code) +
        ",\"ACTION\":\"KEYPRESS\"}]}";
    HttpResponse response;
    if (!api_request("PUT", "/key_command/", body, response, error))
      return false;
  }
  return true;
}

bool VizioOutputBackend::write_mute(int target, std::string &error) {
  /* codeset 5: 2 = Mute Off, 3 = Mute On. */
  const int code = target ? 3 : 2;
  const std::string body =
      "{\"KEYLIST\":[{\"CODESET\":5,\"CODE\":" + std::to_string(code) +
      ",\"ACTION\":\"KEYPRESS\"}]}";
  HttpResponse response;
  return api_request("PUT", "/key_command/", body, response, error);
}

bool VizioOutputBackend::pair(const std::string &pin,
                              std::map<std::string, std::string> &credentials,
                              std::string &error) {
  auto &state = pairing_state();
  std::lock_guard<std::mutex> lock(state.mu);
  const std::string ip = config_.ip;
  if (pin.empty()) {
    state.sessions.erase(ip);
    HttpResponse response;
    const std::string body =
        "{\"DEVICE_ID\":\"ps5vol\",\"DEVICE_NAME\":\"PS5 Volume Bridge\"}";
    if (!api_request("PUT", "/pairing/start", body, response, error))
      return false;
    json::Value root;
    std::string parse_error;
    if (!json::parse(response.body, root, &parse_error) || !root.is_object()) {
      error = "invalid Vizio pairing response";
      return false;
    }
    const json::Value *item = root.find("ITEM");
    if (!item || !item->is_object()) {
      error = "Vizio pairing start failed";
      return false;
    }
    int token = 0, challenge = 0;
    const json::Value *tv = item->find("PAIRING_REQ_TOKEN");
    const json::Value *cv = item->find("CHALLENGE_TYPE");
    if (!tv || !cv || !json::to_int(*tv, token) ||
        !json::to_int(*cv, challenge)) {
      error = "Vizio pairing fields missing";
      return false;
    }
    VizioPairingSession session;
    session.device_id = "ps5vol";
    session.pairing_req_token = token;
    session.challenge_type = challenge;
    state.sessions[ip] = std::move(session);
    error = "pairing started; enter the PIN shown on the TV";
    return false;
  }
  auto session_it = state.sessions.find(ip);
  if (session_it == state.sessions.end()) {
    error = "start Vizio pairing first";
    return false;
  }
  const VizioPairingSession session = session_it->second;
  const std::string body =
      "{\"DEVICE_ID\":\"" + ps5vol::json_escape(session.device_id) +
      "\",\"CHALLENGE_TYPE\":" + std::to_string(session.challenge_type) +
      ",\"RESPONSE_VALUE\":\"" + ps5vol::json_escape(pin) +
      "\",\"PAIRING_REQ_TOKEN\":" + std::to_string(session.pairing_req_token) +
      "}";
  HttpResponse response;
  if (!api_request("PUT", "/pairing/pair", body, response, error)) return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(response.body, root, &parse_error) || !root.is_object() ||
      !api_ok(root, error)) {
    if (error.empty()) error = "invalid Vizio pairing response";
    return false;
  }
  const json::Value *item = root.find("ITEM");
  const json::Value *token =
      item && item->is_object() ? item->find("AUTH_TOKEN") : nullptr;
  if (!token || !token->is_string() || token->string_value.empty()) {
    error = "Vizio pairing did not return a token";
    return false;
  }
  credentials["auth_token"] = token->string_value;
  state.sessions.erase(ip);
  return true;
}

} // namespace ps5vol::host
