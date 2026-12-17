// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/http_profile_output.hpp"

#include "json_value.hpp"

#include <regex.h>
#include <time.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

bool placeholder_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool replace_placeholders(const std::string &tmpl, const auto &value_for,
                          std::string &out, std::string &error) {
  out.clear();
  out.reserve(tmpl.size() + 32);
  for (size_t i = 0; i < tmpl.size(); ++i) {
    if (tmpl[i] != '{' || i + 1 >= tmpl.size() ||
        !placeholder_start(tmpl[i + 1])) {
      out.push_back(tmpl[i]);
      continue;
    }
    const size_t close = tmpl.find('}', i + 1);
    if (close == std::string::npos) {
      error = "unclosed template placeholder";
      return false;
    }
    const std::string name = tmpl.substr(i + 1, close - i - 1);
    std::string value;
    if (!value_for(name, value)) {
      error = "unknown template placeholder '{" + name + "}'";
      return false;
    }
    out += value;
    i = close;
  }
  return true;
}

bool regex_capture(const std::string &pattern, const std::string &input,
                   std::string &capture, std::string &error) {
  regex_t re{};
  if (regcomp(&re, pattern.c_str(), REG_EXTENDED) != 0) {
    error = "invalid status regex";
    return false;
  }
  regmatch_t matches[2]{};
  const int rc = regexec(&re, input.c_str(), 2, matches, 0);
  regfree(&re);
  if (rc == REG_NOMATCH) {
    error = "status regex did not match";
    return false;
  }
  if (rc != 0) {
    error = "status regex failed";
    return false;
  }
  const int idx = matches[1].rm_so >= 0 ? 1 : 0;
  if (matches[idx].rm_so < 0 || matches[idx].rm_eo < matches[idx].rm_so) {
    error = "status regex matched empty range";
    return false;
  }
  capture = input.substr(
      static_cast<size_t>(matches[idx].rm_so),
      static_cast<size_t>(matches[idx].rm_eo - matches[idx].rm_so));
  return true;
}

bool parse_int_text(const std::string &text, int &out) {
  size_t a = 0, b = text.size();
  while (a < b && std::isspace(static_cast<unsigned char>(text[a])))
    ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1])))
    --b;
  if (a >= b) return false;
  const std::string clean = text.substr(a, b - a);
  char *end = nullptr;
  const long value = std::strtol(clean.c_str(), &end, 10);
  if (!end || *end != '\0' || value < -2147483648L || value > 2147483647L)
    return false;
  out = static_cast<int>(value);
  return true;
}

bool parse_number_text(const std::string &text, double &out) {
  size_t a = 0, b = text.size();
  while (a < b && std::isspace(static_cast<unsigned char>(text[a])))
    ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1])))
    --b;
  if (a >= b) return false;
  const std::string clean = text.substr(a, b - a);
  char *end = nullptr;
  const double value = std::strtod(clean.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(value)) return false;
  out = value;
  return true;
}

int scaled_volume(double value, double scale) {
  const double scaled = value * scale;
  if (!std::isfinite(scaled)) return 0;
  if (scaled <= -2147483648.0) return -2147483647 - 1;
  if (scaled >= 2147483647.0) return 2147483647;
  return static_cast<int>(std::llround(scaled));
}

std::string ratio_text(int norm) {
  if (norm < 0) norm = 0;
  if (norm > 100) norm = 100;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(norm) / 100.0);
  return buf;
}

} // namespace

HttpProfileOutput::HttpProfileOutput(OutputProfile profile,
                                     std::unique_ptr<HttpTransport> transport)
    : profile_(std::move(profile)), transport_(std::move(transport)) {}

std::string HttpProfileOutput::id() const {
  return "custom:" + profile_.id;
}

std::string HttpProfileOutput::display_name() const {
  return profile_.name;
}

OutputCapabilities HttpProfileOutput::capabilities() const {
  OutputCapabilities caps;
  caps.volume_min = 0;
  caps.volume_max = 100;
  caps.supports_mute = profile_.has_mute_commands();
  caps.supports_discovery =
      ps5vol::discover::discovery_rule_has_patterns(profile_.discovery);
  caps.builtin = false;
  return caps;
}

bool HttpProfileOutput::configure(const OutputConfig &cfg) {
  OutputConfig resolved = cfg;
  if (resolved.scheme.empty()) resolved.scheme = profile_.default_scheme;
  const bool endpoint_changed =
      !configured_ || config_.id != resolved.id || config_.ip != resolved.ip ||
      config_.scheme != resolved.scheme || config_.port != resolved.port ||
      config_.base_path != resolved.base_path;
  config_ = resolved;
  configured_ = true;
  if (endpoint_changed) {
    opened_ = false;
    transport_->reset();
    volume_ = -1;
    mute_ = -1;
    synced_ = false;
    last_sync_ms_ = 0;
    last_attempt_ms_ = 0;
    last_error_.clear();
    last_error_ms_ = 0;
  }
  return endpoint_changed;
}

bool HttpProfileOutput::open() {
  if (!configured_ || config_.ip.empty()) return false;
  opened_ = true;
  return true;
}

void HttpProfileOutput::reset() {
  opened_ = false;
  transport_->reset();
}

void HttpProfileOutput::set_error(const std::string &message) {
  last_error_ = message.substr(0, 159);
  last_error_ms_ = monotonic_ms();
  synced_ = false;
}

void HttpProfileOutput::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void HttpProfileOutput::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

OutputState HttpProfileOutput::state() const {
  OutputState out;
  out.volume = volume_;
  out.mute = mute_;
  out.synced = synced_;
  out.last_sync_ms = last_sync_ms_;
  out.last_attempt_ms = last_attempt_ms_;
  out.last_error = last_error_;
  out.last_error_ms = last_error_ms_;
  return out;
}

int HttpProfileOutput::device_to_norm(int dev) const {
  const int min = profile_.volume_min;
  const int max = profile_.volume_max;
  if (max <= min) return 0;
  const long long range = static_cast<long long>(max) - min;
  long long offset = static_cast<long long>(dev) - min;
  if (offset <= 0) return 0;
  if (offset >= range) return 100;
  return static_cast<int>((offset * 100 + range / 2) / range);
}

int HttpProfileOutput::norm_to_device(int norm) const {
  const int min = profile_.volume_min;
  const int max = profile_.volume_max;
  if (norm <= 0) return min;
  if (norm >= 100) return max;
  const long long range = static_cast<long long>(max) - min;
  return min +
         static_cast<int>((static_cast<long long>(norm) * range + 50) / 100);
}

std::string HttpProfileOutput::basic_path() const {
  if (!config_.base_path.empty()) return config_.base_path;
  return profile_.base_path;
}

bool HttpProfileOutput::build_url(const std::string &path_template,
                                  const TemplateContext &ctx, std::string &url,
                                  std::string &error) const {
  const auto value_for = [&](const std::string &name, std::string &value) {
    if (name == "ip") {
      value = ctx.ip;
      return true;
    }
    if (name == "scheme") {
      value = ctx.scheme;
      return true;
    }
    if (name == "port") {
      value = std::to_string(ctx.port);
      return true;
    }
    if (name == "base_path") {
      value = ctx.base_path;
      return true;
    }
    if (name == "volume") {
      value = std::to_string(ctx.volume_dev);
      return true;
    }
    if (name == "volume_norm") {
      value = std::to_string(ctx.volume_norm);
      return true;
    }
    if (name == "volume_ratio") {
      value = ratio_text(ctx.volume_norm);
      return true;
    }
    if (name == "target") {
      value = std::to_string(ctx.target_dev);
      return true;
    }
    if (name == "target_norm") {
      value = std::to_string(ctx.target_norm);
      return true;
    }
    if (name == "target_ratio") {
      value = ratio_text(ctx.target_norm);
      return true;
    }
    if (name == "step") {
      value = std::to_string(ctx.step);
      return true;
    }
    if (name == "delta") {
      value = std::to_string(ctx.delta);
      return true;
    }
    if (name == "mute") {
      value = std::to_string(ctx.mute);
      return true;
    }
    return false;
  };
  std::string path;
  if (!replace_placeholders(path_template, value_for, path, error))
    return false;
  const std::string base = basic_path();
  if (!base.empty() && path.rfind(base, 0) != 0) path = base + path;
  if (path.empty() || path[0] != '/') {
    error = "resolved path must start with '/'";
    return false;
  }
  url = ctx.scheme + "://" + ctx.ip;
  if (ctx.port > 0) url += ":" + std::to_string(ctx.port);
  url += path;
  return true;
}

bool HttpProfileOutput::run_step(const ProfileRequestStep &step,
                                 const TemplateContext &ctx, std::string &error,
                                 HttpResponse *response) {
  HttpRequest request;
  request.method = step.method;
  if (!build_url(step.path, ctx, request.url, error)) return false;
  const auto value_for = [&](const std::string &name, std::string &value) {
    if (name == "ip") {
      value = ctx.ip;
      return true;
    }
    if (name == "scheme") {
      value = ctx.scheme;
      return true;
    }
    if (name == "port") {
      value = std::to_string(ctx.port);
      return true;
    }
    if (name == "base_path") {
      value = ctx.base_path;
      return true;
    }
    if (name == "volume") {
      value = std::to_string(ctx.volume_dev);
      return true;
    }
    if (name == "volume_norm") {
      value = std::to_string(ctx.volume_norm);
      return true;
    }
    if (name == "volume_ratio") {
      value = ratio_text(ctx.volume_norm);
      return true;
    }
    if (name == "target") {
      value = std::to_string(ctx.target_dev);
      return true;
    }
    if (name == "target_norm") {
      value = std::to_string(ctx.target_norm);
      return true;
    }
    if (name == "target_ratio") {
      value = ratio_text(ctx.target_norm);
      return true;
    }
    if (name == "step") {
      value = std::to_string(ctx.step);
      return true;
    }
    if (name == "delta") {
      value = std::to_string(ctx.delta);
      return true;
    }
    if (name == "mute") {
      value = std::to_string(ctx.mute);
      return true;
    }
    return false;
  };
  if (!replace_placeholders(step.body, value_for, request.body, error))
    return false;
  request.headers = step.headers;
  request.timeout_ms = 2000;
  HttpResponse local;
  HttpResponse &resp = response ? *response : local;
  if (!transport_->request(request, resp)) {
    error = resp.error.empty() ? "request failed" : resp.error;
    transport_->reset();
    return false;
  }
  if (!resp.ok()) {
    error = "HTTP " + std::to_string(resp.status);
    return false;
  }
  return true;
}

bool HttpProfileOutput::run_steps(const std::vector<ProfileRequestStep> &steps,
                                  const TemplateContext &ctx,
                                  std::string &error) {
  for (const ProfileRequestStep &step : steps)
    if (!run_step(step, ctx, error, nullptr)) return false;
  return true;
}

bool HttpProfileOutput::ensure_synced(int64_t now_ms) {
  if (synced_ && now_ms - last_sync_ms_ <= kSyncMaxAgeMs) return true;
  return sync();
}

bool HttpProfileOutput::fetch_status(std::string &error) {
  TemplateContext ctx;
  ctx.scheme =
      config_.scheme.empty() ? profile_.default_scheme : config_.scheme;
  ctx.ip = config_.ip;
  ctx.port = config_.port > 0 ? config_.port : profile_.default_port;
  ctx.base_path = basic_path();
  ctx.step = config_.step;
  ctx.mute = 0;
  HttpResponse resp;
  if (!run_step(profile_.status, ctx, error, &resp)) return false;

  json::Value root;
  bool json_ready = false;
  const auto ensure_json = [&]() -> bool {
    if (json_ready) return true;
    std::string parse_error;
    if (!json::parse(resp.body, root, &parse_error)) {
      error = "status response is not valid JSON: " + parse_error;
      return false;
    }
    json_ready = true;
    return true;
  };

  const auto read_volume = [&](int &out) -> bool {
    double value = 0.0;
    if (profile_.volume_parser.kind == ProfileValueParser::Kind::Json) {
      if (!ensure_json()) return false;
      const json::Value *v = json::get_path(root, profile_.volume_parser.expr);
      if (!v || !json::to_double(*v, value)) {
        error = "could not parse status volume";
        return false;
      }
      out = scaled_volume(value, profile_.volume_parser.scale);
      return true;
    }
    std::string captured;
    if (!regex_capture(profile_.volume_parser.expr, resp.body, captured, error))
      return false;
    if (!parse_number_text(captured, value)) {
      error = "could not parse status volume";
      return false;
    }
    out = scaled_volume(value, profile_.volume_parser.scale);
    return true;
  };

  int volume_dev = 0;
  if (!read_volume(volume_dev)) return false;
  int mute = 0;
  if (profile_.mute_parser.kind == ProfileValueParser::Kind::Json) {
    if (!ensure_json()) return false;
    const json::Value *v = json::get_path(root, profile_.mute_parser.expr);
    if (!v || !json::to_mute(*v, mute)) {
      error = "could not parse status mute";
      return false;
    }
  } else if (profile_.mute_parser.kind == ProfileValueParser::Kind::Regex) {
    std::string captured;
    if (!regex_capture(profile_.mute_parser.expr, resp.body, captured, error))
      return false;
    std::string lowered = captured;
    for (char &c : lowered)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (lowered == "true" || lowered == "on") {
      mute = 1;
    } else if (lowered == "false" || lowered == "off") {
      mute = 0;
    } else if (!parse_int_text(captured, mute) || (mute != 0 && mute != 1)) {
      error = "could not parse status mute";
      return false;
    }
  }

  volume_ = device_to_norm(volume_dev);
  mute_ = mute;
  return true;
}

bool HttpProfileOutput::sync() {
  last_attempt_ms_ = monotonic_ms();
  std::string error;
  if (!fetch_status(error)) {
    last_attempt_ms_ = monotonic_ms();
    set_error(error);
    transport_->reset();
    return false;
  }
  const int64_t completed = monotonic_ms();
  last_sync_ms_ = completed;
  last_attempt_ms_ = completed;
  synced_ = true;
  return true;
}

bool HttpProfileOutput::send_mute(int target, int64_t now_ms) {
  (void)now_ms;
  const std::vector<ProfileRequestStep> *steps = nullptr;
  if (target == 1 && !profile_.mute_on.empty())
    steps = &profile_.mute_on;
  else if (target == 0 && !profile_.mute_off.empty())
    steps = &profile_.mute_off;
  else if (!profile_.mute_toggle.empty())
    steps = &profile_.mute_toggle;
  if (!steps) return false;
  TemplateContext ctx;
  ctx.scheme =
      config_.scheme.empty() ? profile_.default_scheme : config_.scheme;
  ctx.ip = config_.ip;
  ctx.port = config_.port > 0 ? config_.port : profile_.default_port;
  ctx.base_path = basic_path();
  ctx.step = config_.step;
  ctx.volume_norm = volume_;
  ctx.volume_dev = norm_to_device(volume_);
  ctx.target_norm = volume_;
  ctx.target_dev = ctx.volume_dev;
  ctx.mute = mute_;
  ctx.delta = 0;
  std::string error;
  if (!run_steps(*steps, ctx, error)) {
    set_error(error);
    return false;
  }
  mute_ = target;
  last_sync_ms_ = monotonic_ms();
  return true;
}

void HttpProfileOutput::toggle_mute(int64_t now_ms) {
  if (!profile_.has_mute_commands()) return;
  if (profile_.relative_volume && !profile_.mute_toggle.empty()) {
    /* Relative devices often expose only a single mute-toggle key. */
    TemplateContext ctx;
    ctx.scheme =
        config_.scheme.empty() ? profile_.default_scheme : config_.scheme;
    ctx.ip = config_.ip;
    ctx.port = config_.port > 0 ? config_.port : profile_.default_port;
    ctx.base_path = basic_path();
    ctx.step = config_.step;
    ctx.volume_norm = volume_;
    ctx.volume_dev = norm_to_device(volume_);
    ctx.target_norm = volume_;
    ctx.target_dev = ctx.volume_dev;
    ctx.mute = mute_;
    std::string error;
    if (!run_steps(profile_.mute_toggle, ctx, error)) {
      set_error(error);
      return;
    }
    if (mute_ == 0)
      mute_ = 1;
    else if (mute_ == 1)
      mute_ = 0;
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!ensure_synced(now_ms)) return;
  const int target = mute_ == 1 ? 0 : 1;
  if (!send_mute(target, now_ms)) return;
}

void HttpProfileOutput::send_volume_delta(int delta, int64_t now_ms) {
  if (profile_.relative_volume) {
    if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
      std::string sync_error;
      if (fetch_status(sync_error)) {
        synced_ = true;
        last_sync_ms_ = monotonic_ms();
      } else {
        synced_ = false;
        last_attempt_ms_ = monotonic_ms();
      }
    }
    if (mute_ == 1 && profile_.unmute_on_volume) {
      if (!send_mute(0, now_ms)) return;
    }
    const int target_norm =
        volume_ >= 0 ? std::max(0, std::min(100, volume_ + delta)) : -1;
    TemplateContext ctx;
    ctx.scheme =
        config_.scheme.empty() ? profile_.default_scheme : config_.scheme;
    ctx.ip = config_.ip;
    ctx.port = config_.port > 0 ? config_.port : profile_.default_port;
    ctx.base_path = basic_path();
    ctx.step = config_.step;
    ctx.volume_norm = volume_;
    ctx.volume_dev = norm_to_device(volume_);
    ctx.target_norm = target_norm >= 0 ? target_norm : volume_;
    ctx.target_dev = norm_to_device(ctx.target_norm);
    ctx.delta = delta;
    ctx.mute = mute_;
    const std::vector<ProfileRequestStep> &steps =
        delta > 0 ? profile_.volume_up : profile_.volume_down;
    const int presses = std::max(1, std::min(20, delta < 0 ? -delta : delta));
    std::string error;
    for (int i = 0; i < presses; ++i) {
      if (!run_steps(steps, ctx, error)) {
        set_error(error);
        return;
      }
    }
    if (target_norm >= 0) volume_ = target_norm;
    last_sync_ms_ = monotonic_ms();
    return;
  }
  if (!ensure_synced(now_ms)) return;
  if (volume_ < 0) {
    set_error("volume state is unknown");
    return;
  }
  if (mute_ == 1 && profile_.unmute_on_volume) {
    if (!send_mute(0, now_ms)) return;
  }
  const int target_norm = std::max(0, std::min(100, volume_ + delta));
  TemplateContext ctx;
  ctx.scheme =
      config_.scheme.empty() ? profile_.default_scheme : config_.scheme;
  ctx.ip = config_.ip;
  ctx.port = config_.port > 0 ? config_.port : profile_.default_port;
  ctx.base_path = basic_path();
  ctx.step = config_.step;
  ctx.volume_norm = volume_;
  ctx.volume_dev = norm_to_device(volume_);
  ctx.target_norm = target_norm;
  ctx.target_dev = norm_to_device(target_norm);
  ctx.delta = delta;
  ctx.mute = mute_;
  const std::vector<ProfileRequestStep> &steps =
      delta > 0 ? profile_.volume_up : profile_.volume_down;
  std::string error;
  if (!run_steps(steps, ctx, error)) {
    set_error(error);
    return;
  }
  volume_ = target_norm;
  last_sync_ms_ = monotonic_ms();
}

void HttpProfileOutput::volume_up(int64_t now_ms) {
  send_volume_delta(config_.step, now_ms);
}

void HttpProfileOutput::volume_down(int64_t now_ms) {
  send_volume_delta(-config_.step, now_ms);
}

} // namespace ps5vol::host
