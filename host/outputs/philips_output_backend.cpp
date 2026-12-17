// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/philips_output_backend.hpp"

#include "json_value.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

namespace ps5vol::host {

namespace {

std::string base64_encode(const std::string &in) {
  static const char *kAlphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  while (i + 2 < in.size()) {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) |
                       (static_cast<unsigned char>(in[i + 1]) << 8) |
                       static_cast<unsigned char>(in[i + 2]);
    out.push_back(kAlphabet[(v >> 18) & 63]);
    out.push_back(kAlphabet[(v >> 12) & 63]);
    out.push_back(kAlphabet[(v >> 6) & 63]);
    out.push_back(kAlphabet[v & 63]);
    i += 3;
  }
  if (i < in.size()) {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    if (i + 1 < in.size()) v |= static_cast<unsigned char>(in[i + 1]) << 8;
    out.push_back(kAlphabet[(v >> 18) & 63]);
    out.push_back(kAlphabet[(v >> 12) & 63]);
    out.push_back(i + 1 < in.size() ? kAlphabet[(v >> 6) & 63] : '=');
    out.push_back('=');
  }
  return out;
}

int to_norm(int device, int min_v, int max_v) {
  if (max_v <= min_v) return 0;
  const int range = max_v - min_v;
  int offset = device - min_v;
  if (offset < 0) offset = 0;
  if (offset > range) offset = range;
  return (offset * 100 + range / 2) / range;
}

int to_device(int norm, int min_v, int max_v) {
  if (max_v <= min_v) return min_v;
  return min_v + (norm * (max_v - min_v) + 50) / 100;
}

} // namespace

std::vector<std::pair<std::string, std::string>>
PhilipsOutputBackend::auth_headers() const {
  std::vector<std::pair<std::string, std::string>> headers;
  const std::string username = config_.option("username");
  const std::string password = config_.option("password");
  if (!username.empty() || !password.empty()) {
    headers.emplace_back("Authorization",
                         "Basic " + base64_encode(username + ":" + password));
  }
  return headers;
}

bool PhilipsOutputBackend::api_request(
    const char *method, const std::string &path,
    const std::vector<std::pair<std::string, std::string>> &headers,
    const std::string &body, HttpResponse &response, std::string &error) {
  HttpRequest req;
  req.method = method;
  const int default_for_scheme = scheme_ == "https" ? 443 : 80;
  req.url = scheme_ + "://" + config_.ip;
  if (port_ != default_for_scheme) req.url += ":" + std::to_string(port_);
  req.url += path;
  auto all_headers = auth_headers();
  all_headers.insert(all_headers.end(), headers.begin(), headers.end());
  req.headers = all_headers;
  req.body = body;
  req.timeout_ms = 2000;
  return request_absolute(req, response, error);
}

bool PhilipsOutputBackend::ensure_api(std::string &error) {
  if (api_ready_) return true;
  std::vector<std::pair<std::string, int>> endpoints;
  if (config_.port > 0) {
    endpoints.emplace_back(config_.scheme.empty() ? "http" : config_.scheme,
                           config_.port);
  } else {
    endpoints = {{"http", 1925}, {"https", 1926}};
  }
  const std::vector<std::string> prefixes = {"/6", "/1"};
  for (const auto &endpoint : endpoints) {
    for (const std::string &prefix : prefixes) {
      scheme_ = endpoint.first;
      port_ = endpoint.second;
      HttpResponse response;
      std::string ignored;
      if (api_request("GET", prefix + "/system", {}, "", response, ignored)) {
        api_prefix_ = prefix;
        api_ready_ = true;
        return true;
      }
    }
  }
  error = "Philips JointSpace API not reachable";
  return false;
}

bool PhilipsOutputBackend::fetch_status(int &volume_norm, int &mute,
                                        std::string &error) {
  if (!ensure_api(error)) return false;
  HttpResponse response;
  if (!api_request("GET", api_prefix_ + "/audio/volume", {}, "", response,
                   error))
    return false;
  json::Value root;
  std::string parse_error;
  if (!json::parse(response.body, root, &parse_error) || !root.is_object()) {
    error = "invalid Philips JSON";
    return false;
  }
  int current = 0, min_v = 0, max_v = 100, mute_value = 0;
  const json::Value *cur_v = root.find("current");
  const json::Value *muted_v = root.find("muted");
  if (!cur_v || !json::to_int(*cur_v, current) || !muted_v ||
      !json::to_mute(*muted_v, mute_value)) {
    error = "could not parse Philips volume";
    return false;
  }
  const json::Value *min_vj = root.find("min");
  const json::Value *max_vj = root.find("max");
  if (!min_vj || !json::to_int(*min_vj, min_v)) min_v = 0;
  if (!max_vj || !json::to_int(*max_vj, max_v)) max_v = 100;
  if (max_v <= min_v) max_v = min_v + 100;
  min_volume_ = min_v;
  max_volume_ = max_v;
  volume_norm = to_norm(current, min_v, max_v);
  mute = mute_value ? 1 : 0;
  return true;
}

bool PhilipsOutputBackend::write_volume(int target_norm, std::string &error) {
  if (!ensure_api(error)) return false;
  const int device = to_device(target_norm, min_volume_, max_volume_);
  const std::string body = "{\"volume\":" + std::to_string(device) + "}";
  std::vector<std::pair<std::string, std::string>> headers;
  headers.emplace_back("Content-Type", "application/json");
  HttpResponse response;
  return api_request("POST", api_prefix_ + "/audio/volume", headers, body,
                     response, error);
}

bool PhilipsOutputBackend::write_mute(int target, std::string &error) {
  if (!ensure_api(error)) return false;
  const std::string body =
      std::string("{\"muted\":") + (target ? "true" : "false") + "}";
  std::vector<std::pair<std::string, std::string>> headers;
  headers.emplace_back("Content-Type", "application/json");
  HttpResponse response;
  return api_request("POST", api_prefix_ + "/audio/mute", headers, body,
                     response, error);
}

} // namespace ps5vol::host
