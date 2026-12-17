/* LAN settings page for the PS5 volume bridge.
 *
 * Serves a small self-contained page on port 8085 and a tiny JSON/form API:
 *   GET  /              -> embedded HTML page
 *   GET  /api/config    -> current applied config + live WiiM/watcher/tile
 * status POST /api/config    -> form fields wiim_ip, volume_step, controls, PIN
 * changes POST /api/volume    -> form field action=up|down|mute (quick test
 * buttons) GET  /api/learn     -> latest raw primary-controller button state
 *   GET  /api/logs      -> version + tails of the host/watcher/crash logs
 *   GET  /api/discover  -> SSDP-discovered WiiM/Linkplay devices (blocking)
 *
 * Saving writes /data/ps5vol/config.ini atomically and asks the network
 * worker to reload it. /api/ endpoints are gated by an optional settings PIN,
 * requests must carry an allowed Host header (IP literal or localhost), and
 * POSTs with an Origin/Referer must match http://<Host>. Intended for a trusted
 * home LAN only. One short-lived thread per connection, max 4 clients.
 */
#include "settings_server.hpp"

#include "button_table.hpp"
#include "config_store.hpp"
#include "config_util.hpp"
#include "home_tile.hpp"
#include "json_util.hpp"
#include "json_value.hpp"
#include "net_bridge.hpp"
#include "output_credentials.hpp"
#include "outputs/output_config.hpp"
#include "outputs/profile_store.hpp"
#include "runtime_status.hpp"
#include "settings_util.hpp"
#include "version.hpp"
#include "web_assets.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr int kPort = ps5vol::host::kSettingsPort;
constexpr size_t kMaxHead = 8192;
constexpr size_t kMaxBody = 40960;
constexpr int kTimeoutSec = 5;
constexpr int kMaxClients = 4;
#ifdef PS5VOL_HOST_TESTS
constexpr int64_t kRequestDeadlineMs = 500;
#else
constexpr int64_t kRequestDeadlineMs = 5000;
#endif

std::atomic<int> g_clients{0};
int g_port = kPort;
std::string g_page_cache;
pthread_mutex_t g_config_mu = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t g_credentials_mu = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t g_profiles_mu = PTHREAD_MUTEX_INITIALIZER;
ps5vol::host::SettingsBackend *g_backend = nullptr;
ps5vol::host::ConfigStore *g_store = nullptr;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct ConfigGuard {
  ConfigGuard() { pthread_mutex_lock(&g_config_mu); }
  ~ConfigGuard() { pthread_mutex_unlock(&g_config_mu); }
};

struct CredentialsGuard {
  CredentialsGuard() { pthread_mutex_lock(&g_credentials_mu); }
  ~CredentialsGuard() { pthread_mutex_unlock(&g_credentials_mu); }
};

struct ProfileGuard {
  ProfileGuard() { pthread_mutex_lock(&g_profiles_mu); }
  ~ProfileGuard() { pthread_mutex_unlock(&g_profiles_mu); }
};

const char *reason(int code) {
  switch (code) {
  case 200:
    return "OK";
  case 400:
    return "Bad Request";
  case 401:
    return "Unauthorized";
  case 403:
    return "Forbidden";
  case 404:
    return "Not Found";
  case 405:
    return "Method Not Allowed";
  case 408:
    return "Request Timeout";
  case 409:
    return "Conflict";
  case 413:
    return "Payload Too Large";
  case 429:
    return "Too Many Requests";
  case 500:
    return "Internal Server Error";
  case 502:
    return "Bad Gateway";
  case 503:
    return "Service Unavailable";
  default:
    return "Error";
  }
}

bool send_all(int fd, const char *p, size_t n) {
  while (n > 0) {
    const ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return false;
    p += w;
    n -= (size_t)w;
  }
  return true;
}

void respond(int fd, int code, const char *type, const char *body, size_t len) {
  char head[1024];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %d %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %zu\r\n"
                         "Cache-Control: no-store\r\n"
                         "X-Content-Type-Options: nosniff\r\n"
                         "X-Frame-Options: DENY\r\n"
                         "Referrer-Policy: no-referrer\r\n"
                         "Content-Security-Policy: default-src 'self'; "
                         "script-src 'self' 'unsafe-inline'; "
                         "style-src 'self' 'unsafe-inline'; "
                         "connect-src 'self'; img-src 'self' data:; "
                         "base-uri 'none'; frame-ancestors 'none'; "
                         "form-action 'self'\r\n"
                         "Connection: close\r\n\r\n",
                         code, reason(code), type, len);
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)send_all(fd, head, (size_t)n);
    (void)send_all(fd, body, len);
  }
}

void respond_json(int fd, int code, const char *json) {
  respond(fd, code, "application/json; charset=utf-8", json, strlen(json));
}

void respond_error(int fd, int code, const char *message) {
  char json[256];
  snprintf(json, sizeof(json), "{\"ok\":false,\"error\":\"%s\"}", message);
  respond_json(fd, code, json);
}

void respond_error_detail(int fd, int code, const std::string &message) {
  const std::string json =
      "{\"ok\":false,\"error\":\"" + ps5vol::json_escape(message) + "\"}";
  respond(fd, code, "application/json; charset=utf-8", json.data(),
          json.size());
}

using ps5vol::canonical_modifier;
using ps5vol::modifier_conflicts_with_axis;
using ps5vol::host::clear_output_options;
using ps5vol::host::delete_output_profile;
using ps5vol::host::find_output_profile_file;
using ps5vol::host::load_output_options;
using ps5vol::host::output_profiles_dir;
using ps5vol::host::OutputConfig;
using ps5vol::host::OutputDescriptor;
using ps5vol::host::OutputPairResult;
using ps5vol::host::OutputProbeResult;
using ps5vol::host::OutputProfile;
using ps5vol::host::parse_output_profile_json;
using ps5vol::host::read_output_profile_raw;
using ps5vol::host::save_output_options;
using ps5vol::host::save_output_profile;
using ps5vol::host::valid_output_profile_id;
using ps5vol::web::ConfigReadStatus;
using ps5vol::web::ConfigValues;
using ps5vol::web::form_get;
using ps5vol::web::header_count;
using ps5vol::web::header_value;
using ps5vol::web::host_allowed;
using ps5vol::web::normalize_axis;
using ps5vol::web::parse_content_length;
using ps5vol::web::same_origin_post;
using ps5vol::web::trim_string;
using ps5vol::web::url_decode;
using ps5vol::web::valid_output_id;
using ps5vol::web::valid_pin;
using ps5vol::web::valid_unicast_ipv4;

void respond_config(int fd, const ConfigValues &cfg) {
  NetBridgeState s{};
  s = g_backend->net_state();
  const std::string config_ip =
      valid_unicast_ipv4(cfg.wiim_ip) ? cfg.wiim_ip : std::string();
  const std::string applied_ip =
      s.wiim_ip[0] ? std::string(s.wiim_ip) : std::string();
  const std::string applied_scheme =
      s.wiim_scheme[0] ? std::string(s.wiim_scheme) : cfg.wiim_scheme;
  const int applied_step = s.volume_step > 0 ? s.volume_step : cfg.volume_step;
  const bool configured = !applied_ip.empty();
  const bool synced = configured && s.synced;
  const ps5vol::RuntimeStatus rt = g_backend->runtime_status();
  const HomeTileState tile = g_backend->tile_state();
  const std::string output_id =
      cfg.output.empty() ? std::string("wiim") : cfg.output;
  char head[1024];
  snprintf(head, sizeof(head),
           "{\"version\":\"%s\",\"output\":\"%s\",\"wiim_ip\":\"%s\","
           "\"wiim_scheme\":\"%s\","
           "\"volume_step\":%d,\"applied_wiim_ip\":\"%s\","
           "\"applied_wiim_scheme\":\"%s\",\"applied_volume_step\":%d,"
           "\"control_modifier\":\"%s\",\"control_axis\":\"%s\","
           "\"pin_set\":%s,\"synced\":%s,\"volume\":%d,\"mute\":%s,"
           "\"age_ms\":%lld,\"watcher_online\":%s,\"watcher_pid\":%d,"
           "\"shell_pid\":%d,\"inject_failures\":%d,\"inject_gave_up\":%s,"
           "\"tile_on\":%s,\"tile_busy\":%s,\"tile_error\":\"",
           ps5vol::kVersion, output_id.c_str(), config_ip.c_str(),
           cfg.wiim_scheme.c_str(), cfg.volume_step, applied_ip.c_str(),
           applied_scheme.c_str(), applied_step, cfg.control_modifier.c_str(),
           cfg.control_axis.c_str(), cfg.has_pin() ? "true" : "false",
           synced ? "true" : "false", synced ? s.volume : -1,
           (synced && s.mute) ? "true" : "false",
           synced ? s.last_sync_age_ms : -1LL,
           rt.watcher_online ? "true" : "false", rt.watcher_pid, rt.shell_pid,
           rt.inject_failures, rt.inject_gave_up ? "true" : "false",
           tile.on ? "true" : "false", tile.busy ? "true" : "false");
  std::string json(head);
  json += ps5vol::json_escape(tile.error);
  char tail[256];
  snprintf(tail, sizeof(tail),
           "\",\"last_event\":%d,\"last_event_age_ms\":%lld,"
           "\"last_error\":\"",
           s.last_event, s.last_event_age_ms);
  json += tail;
  json += ps5vol::json_escape(s.last_error);
  snprintf(tail, sizeof(tail), "\",\"last_error_age_ms\":%lld}",
           s.last_error_age_ms);
  json += tail;
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void respond_learn(int fd, bool start) {
  RawInputState s{};
  g_backend->arm_raw_capture(start, &s);
  char json[256];
  snprintf(json, sizeof(json),
           "{\"current_mask\":%u,\"chord_mask\":%u,"
           "\"completed_seq\":%llu,\"completed_age_ms\":%lld}",
           s.current_mask, s.chord_mask, (unsigned long long)s.completed_seq,
           s.completed_age_ms);
  respond_json(fd, 200, json);
}

/* Last kTailBytes of a file, starting at a line boundary when truncated.
 * Missing/unreadable files read as "". */
std::string read_tail(const char *path, size_t max_bytes) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return "";
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return "";
  }
  const off_t size = lseek(fd, 0, SEEK_END);
  if (size <= 0) {
    close(fd);
    return "";
  }
  const off_t start = size > (off_t)max_bytes ? size - (off_t)max_bytes : 0;
  if (lseek(fd, start, SEEK_SET) < 0) {
    close(fd);
    return "";
  }
  std::string out;
  out.resize((size_t)(size - start));
  size_t got = 0;
  while (got < out.size()) {
    const ssize_t n = read(fd, &out[got], out.size() - got);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    got += (size_t)n;
  }
  close(fd);
  out.resize(got);
  if (start > 0) {
    const size_t nl = out.find('\n');
    if (nl != std::string::npos) out.erase(0, nl + 1);
  }
  return out;
}

void respond_logs(int fd) {
  static constexpr size_t kTail = 8192;
  const std::string host = read_tail("/data/ps5vol/volbridge.log", kTail);
  const std::string watcher = read_tail("/data/ps5vol/shellui.log", kTail);
  const std::string crash = read_tail("/data/ps5vol/crash.log", kTail);
  std::string json;
  json.reserve(host.size() + watcher.size() + crash.size() + 256);
  json += "{\"version\":\"";
  json += ps5vol::json_escape(ps5vol::kVersion);
  json += "\",\"host\":\"";
  json += ps5vol::json_escape(host);
  json += "\",\"watcher\":\"";
  json += ps5vol::json_escape(watcher);
  json += "\",\"crash\":\"";
  json += ps5vol::json_escape(crash);
  json += "\"}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void respond_discover(int fd) {
  const std::string json = g_backend->discover_json(1800);
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

/* The page's JavaScript button table is generated from the same shared table
 * the watcher and server use, so capture and parsing cannot drift apart. */
std::string build_page() {
  std::string buttons = "[";
  for (size_t i = 0; i < ps5vol::kButtonCount; ++i) {
    if (i != 0) buttons += ",";
    char item[160];
    snprintf(item, sizeof(item), "{bit:0x%x,id:'%s',label:'%s'}",
             ps5vol::kButtons[i].bit, ps5vol::kButtons[i].id,
             ps5vol::kButtons[i].label);
    buttons += item;
  }
  buttons += "]";
  std::string page = ps5vol::generated::page_template();
  const std::string marker = "__BUTTONS__";
  const size_t pos = page.find(marker);
  if (pos != std::string::npos) page.replace(pos, marker.size(), buttons);
  return page;
}

std::string effective_output_id(const ConfigValues &cfg) {
  return cfg.output.empty() ? std::string("wiim") : cfg.output;
}

bool find_output_descriptor(const std::string &id, OutputDescriptor &out) {
  const std::vector<OutputDescriptor> outputs = g_backend->list_outputs();
  for (const OutputDescriptor &desc : outputs) {
    if (desc.id == id) {
      out = desc;
      return true;
    }
  }
  return false;
}

/* Accepts `custom:<profile-id>`, `<profile-id>` (normalized to custom:) or
 * any registered built-in output ID from an API route suffix. */
std::string output_route_id(std::string raw) {
  raw = url_decode(raw);
  if (raw.rfind("custom:", 0) == 0) {
    const std::string profile_id = raw.substr(7);
    return valid_output_profile_id(profile_id) ? raw : std::string();
  }
  if (valid_output_profile_id(raw)) {
    OutputDescriptor desc;
    if (find_output_descriptor(raw, desc) && desc.builtin) return raw;
    return "custom:" + raw;
  }
  return std::string();
}

void append_output_descriptor_json(std::string &json,
                                   const OutputDescriptor &desc) {
  json +=
      "{\"id\":\"" + ps5vol::json_escape(desc.id) + "\",\"name\":\"" +
      ps5vol::json_escape(desc.display_name) +
      "\",\"builtin\":" + (desc.builtin ? "true" : "false") +
      ",\"supports_mute\":" +
      (desc.capabilities.supports_mute ? "true" : "false") +
      ",\"supports_discovery\":" +
      (desc.capabilities.supports_discovery ? "true" : "false") +
      ",\"volume_min\":" + std::to_string(desc.capabilities.volume_min) +
      ",\"volume_max\":" + std::to_string(desc.capabilities.volume_max) +
      ",\"supports_pairing\":" + (desc.supports_pairing ? "true" : "false") +
      ",\"credential_keys\":[";
  for (size_t i = 0; i < desc.credential_keys.size(); ++i) {
    if (i > 0) json += ",";
    json += "\"" + ps5vol::json_escape(desc.credential_keys[i]) + "\"";
  }
  json += "],\"auth_set\":[";
  std::map<std::string, std::string> options;
  (void)load_output_options(desc.id, options);
  bool first = true;
  for (const auto &entry : options) {
    if (entry.second.empty()) continue;
    if (!first) json += ",";
    first = false;
    json += "\"" + ps5vol::json_escape(entry.first) + "\"";
  }
  json += "]}";
}

void respond_outputs(int fd, const ConfigValues &cfg) {
  const std::vector<OutputDescriptor> outputs = g_backend->list_outputs();
  std::string json = "{\"active\":\"" +
                     ps5vol::json_escape(effective_output_id(cfg)) +
                     "\",\"outputs\":[";
  for (size_t i = 0; i < outputs.size(); ++i) {
    if (i > 0) json += ",";
    append_output_descriptor_json(json, outputs[i]);
  }
  json += "]}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void respond_output_detail(int fd, const std::string &raw_id) {
  const std::string id = output_route_id(raw_id);
  OutputDescriptor desc;
  if (id.empty() || !find_output_descriptor(id, desc)) {
    respond_error(fd, 404, "output not found");
    return;
  }
  std::string json = "{\"output\":";
  append_output_descriptor_json(json, desc);
  json += ",\"raw\":";
  if (!desc.builtin) {
    const std::string profile_id = id.substr(7);
    std::string path, raw, err;
    if (find_output_profile_file(output_profiles_dir(), profile_id, path) &&
        read_output_profile_raw(path, raw, err))
      json += "\"" + ps5vol::json_escape(raw) + "\"";
    else
      json += "null";
  } else {
    json += "null";
  }
  json += "}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

bool profile_from_json_value(const ps5vol::json::Value &value,
                             OutputProfile &profile, std::string &raw,
                             std::string &error) {
  if (value.is_string()) {
    raw = value.string_value;
    return parse_output_profile_json(raw, profile, error);
  }
  if (!value.is_object()) {
    error = "profile must be a JSON object or string";
    return false;
  }
  raw = ps5vol::json::stringify(value);
  return parse_output_profile_json(raw, profile, error);
}

void handle_post_output_test(int fd, const std::string &body) {
  ps5vol::json::Value root;
  std::string error;
  if (!ps5vol::json::parse(body, root, &error) || !root.is_object()) {
    respond_error_detail(fd, 400, error.empty() ? "invalid JSON body" : error);
    return;
  }
  const ps5vol::json::Value *profile_v = root.find("profile");
  if (!profile_v) {
    respond_error_detail(fd, 400, "missing profile");
    return;
  }
  OutputProfile profile;
  std::string raw;
  if (!profile_from_json_value(*profile_v, profile, raw, error)) {
    respond_error_detail(fd, 400, error);
    return;
  }
  const ps5vol::json::Value *ip_v = root.find("ip");
  if (!ip_v || !ip_v->is_string()) {
    respond_error_detail(fd, 400, "missing ip");
    return;
  }
  std::string scheme;
  if (const ps5vol::json::Value *s = root.find("scheme")) {
    if (!s->is_string()) {
      respond_error_detail(fd, 400, "scheme must be a string");
      return;
    }
    scheme = s->string_value;
    trim_string(scheme);
    if (!scheme.empty() && scheme != "http" && scheme != "https") {
      respond_error_detail(fd, 400, "scheme must be http or https");
      return;
    }
  }
  int port = 0;
  if (const ps5vol::json::Value *p = root.find("port")) {
    if (!ps5vol::json::to_int(*p, port) || port < 0 || port > 65535) {
      respond_error_detail(fd, 400, "port must be 0-65535");
      return;
    }
  }
  int step = 1;
  if (const ps5vol::json::Value *s = root.find("step")) {
    if (!ps5vol::json::to_int(*s, step) || step < 1 || step > 20) {
      respond_error_detail(fd, 400, "step must be 1-20");
      return;
    }
  }
  if (!valid_unicast_ipv4(ip_v->string_value)) {
    respond_error_detail(fd, 400, "ip must be a valid unicast IPv4 address");
    return;
  }
  OutputConfig cfg;
  cfg.id = "custom:" + profile.id;
  cfg.ip = ip_v->string_value;
  cfg.scheme = scheme;
  cfg.port = port;
  cfg.step = step;
  const OutputProbeResult result = g_backend->probe_output(profile, cfg);
  if (!result.ok) {
    respond_error_detail(fd, 502,
                         result.error.empty() ? "probe failed" : result.error);
    return;
  }
  const std::string json =
      "{\"ok\":true,\"volume\":" + std::to_string(result.volume) +
      ",\"mute\":" + std::to_string(result.mute) + "}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void handle_post_output_save(int fd, const std::string &raw_id,
                             const std::string &body) {
  const std::string id = output_route_id(raw_id);
  if (id.empty()) {
    respond_error(fd, 400, "invalid output id");
    return;
  }
  if (id.rfind("custom:", 0) != 0) {
    respond_error_detail(fd, 400, "built-in output cannot be modified");
    return;
  }
  const std::string profile_id = id.substr(7);
  OutputProfile profile;
  std::string error;
  if (!parse_output_profile_json(body, profile, error)) {
    respond_error_detail(fd, 400, error);
    return;
  }
  if (profile.id != profile_id) {
    respond_error_detail(fd, 400, "profile id does not match URL id");
    return;
  }
  {
    ProfileGuard guard;
    if (!save_output_profile(output_profiles_dir(), body, profile, error)) {
      respond_error_detail(fd, 500, error);
      return;
    }
    g_backend->reload_outputs();
  }
  g_backend->request_reload();
  const std::string json =
      "{\"ok\":true,\"id\":\"" + ps5vol::json_escape(id) + "\"}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void handle_delete_output(int fd, const ConfigValues &cfg,
                          const std::string &raw_id) {
  const std::string id = output_route_id(raw_id);
  if (id.empty()) {
    respond_error(fd, 404, "output not found");
    return;
  }
  if (id.rfind("custom:", 0) != 0) {
    respond_error_detail(fd, 400, "built-in output cannot be deleted");
    return;
  }
  if (effective_output_id(cfg) == id) {
    respond_error_detail(fd, 409,
                         "select another output before deleting this one");
    return;
  }
  const std::string profile_id = id.substr(7);
  std::string error;
  {
    ProfileGuard guard;
    if (!delete_output_profile(output_profiles_dir(), profile_id, error)) {
      respond_error_detail(fd, error == "profile not found" ? 404 : 500, error);
      return;
    }
    g_backend->reload_outputs();
  }
  g_backend->request_reload();
  respond_json(fd, 200, "{\"ok\":true}");
}

bool split_output_action(const std::string &raw, std::string &id_raw,
                         std::string &action) {
  const size_t slash = raw.rfind('/');
  if (slash == std::string::npos || slash == 0) return false;
  action = raw.substr(slash + 1);
  if (action != "auth" && action != "pair") return false;
  id_raw = raw.substr(0, slash);
  return true;
}

void handle_post_output_auth(int fd, const std::string &raw_id,
                             const std::string &body) {
  const std::string id = output_route_id(raw_id);
  OutputDescriptor desc;
  if (id.empty() || !find_output_descriptor(id, desc)) {
    respond_error(fd, 404, "output not found");
    return;
  }
  ps5vol::json::Value root;
  std::string error;
  if (!ps5vol::json::parse(body, root, &error) || !root.is_object()) {
    respond_error_detail(fd, 400, error.empty() ? "invalid JSON body" : error);
    return;
  }
  {
    CredentialsGuard guard;
    std::map<std::string, std::string> options;
    (void)load_output_options(id, options);
    for (const auto &entry : root.object) {
      if (!entry.second.is_string()) {
        respond_error_detail(fd, 400, "credential values must be strings");
        return;
      }
      if (entry.second.string_value.empty())
        options.erase(entry.first);
      else
        options[entry.first] = entry.second.string_value;
    }
    if (!save_output_options(id, options, error)) {
      respond_error_detail(fd, 400, error);
      return;
    }
  }
  g_backend->request_reload();
  respond_json(fd, 200, "{\"ok\":true}");
}

void handle_delete_output_auth(int fd, const std::string &raw_id) {
  const std::string id = output_route_id(raw_id);
  OutputDescriptor desc;
  if (id.empty() || !find_output_descriptor(id, desc)) {
    respond_error(fd, 404, "output not found");
    return;
  }
  std::string error;
  {
    CredentialsGuard guard;
    if (!clear_output_options(id, error)) {
      respond_error_detail(fd, 500, error);
      return;
    }
  }
  g_backend->request_reload();
  respond_json(fd, 200, "{\"ok\":true}");
}

void handle_post_output_pair(int fd, const std::string &raw_id,
                             const std::string &body) {
  const std::string id = output_route_id(raw_id);
  OutputDescriptor desc;
  if (id.empty() || !find_output_descriptor(id, desc)) {
    respond_error(fd, 404, "output not found");
    return;
  }
  if (!desc.supports_pairing) {
    respond_error_detail(fd, 400, "pairing is not supported by this output");
    return;
  }
  ps5vol::json::Value root;
  std::string error;
  if (!ps5vol::json::parse(body, root, &error) || !root.is_object()) {
    respond_error_detail(fd, 400, error.empty() ? "invalid JSON body" : error);
    return;
  }
  const ps5vol::json::Value *ip_v = root.find("ip");
  if (!ip_v || !ip_v->is_string() || !valid_unicast_ipv4(ip_v->string_value)) {
    respond_error_detail(fd, 400, "ip must be a valid unicast IPv4 address");
    return;
  }
  std::string pin;
  if (const ps5vol::json::Value *pin_v = root.find("pin")) {
    if (!pin_v->is_string()) {
      respond_error_detail(fd, 400, "pin must be a string");
      return;
    }
    pin = pin_v->string_value;
  }
  const OutputPairResult result =
      g_backend->pair_output(id, ip_v->string_value, pin);
  if (result.need_pin) {
    const std::string json =
        "{\"ok\":true,\"need_pin\":true,\"message\":\"" +
        ps5vol::json_escape(result.message.empty() ? result.error
                                                   : result.message) +
        "\"}";
    respond(fd, 200, "application/json; charset=utf-8", json.data(),
            json.size());
    return;
  }
  if (!result.ok) {
    respond_error_detail(
        fd, 502, result.error.empty() ? "pairing failed" : result.error);
    return;
  }
  {
    CredentialsGuard guard;
    std::map<std::string, std::string> options;
    (void)load_output_options(id, options);
    for (const auto &entry : result.credentials) {
      if (!entry.second.empty()) options[entry.first] = entry.second;
    }
    if (!save_output_options(id, options, error)) {
      respond_error_detail(fd, 500, error);
      return;
    }
  }
  g_backend->request_reload();
  const std::string json =
      "{\"ok\":true,\"need_pin\":false,\"message\":\"" +
      ps5vol::json_escape(result.message.empty() ? "paired" : result.message) +
      "\"}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void handle_post_config(int fd, const std::string &body) {
  std::string ip, step_text;
  if (!form_get(body, "wiim_ip", ip) ||
      !form_get(body, "volume_step", step_text)) {
    respond_error(fd, 400, "missing wiim_ip or volume_step");
    return;
  }
  if (!valid_unicast_ipv4(ip)) {
    respond_error(fd, 400, "wiim_ip must be a valid unicast IPv4 address");
    return;
  }
  if (step_text.empty() || step_text.size() > 2) {
    respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
    return;
  }
  long step = 0;
  for (const char c : step_text) {
    if (c < '0' || c > '9') {
      respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
      return;
    }
    step = step * 10 + (c - '0');
  }
  if (step < 1 || step > 20) {
    respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
    return;
  }

  /* Serialize the read-modify-write of config.ini across client threads. */
  ConfigGuard config_guard;

  /* Control fields are optional for older clients: keep the current values
   * when omitted. */
  ConfigValues current;
  const ConfigReadStatus read_status = g_store->load(current);
  if (read_status == ConfigReadStatus::Error ||
      read_status == ConfigReadStatus::TooLarge) {
    respond_error(fd, 500,
                  read_status == ConfigReadStatus::TooLarge
                      ? "config.ini is too large"
                      : "could not read config.ini");
    return;
  }
  std::string modifier = current.control_modifier;
  std::string axis = current.control_axis;
  std::string scheme = current.wiim_scheme;
  std::string output = current.output;
  std::string modifier_in, axis_in, scheme_in, output_in;
  if (form_get(body, "output", output_in)) {
    trim_string(output_in);
    if (!valid_output_id(output_in)) {
      respond_error(fd, 400, "invalid output id");
      return;
    }
    OutputDescriptor output_desc;
    if (!find_output_descriptor(output_in, output_desc)) {
      respond_error_detail(fd, 400, "unknown output");
      return;
    }
    output = output_in;
  }
  if (form_get(body, "control_modifier", modifier_in)) {
    modifier = canonical_modifier(modifier_in);
    if (modifier.empty()) {
      respond_error(
          fd, 400, "control_modifier must be 1-4 valid buttons separated by +");
      return;
    }
  }
  if (form_get(body, "control_axis", axis_in)) {
    axis = normalize_axis(axis_in);
    if (axis.empty()) {
      respond_error(fd, 400, "invalid control_axis");
      return;
    }
  }
  if (form_get(body, "wiim_scheme", scheme_in)) {
    trim_string(scheme_in);
    if (scheme_in != "http" && scheme_in != "https") {
      respond_error(fd, 400, "wiim_scheme must be http or https");
      return;
    }
    scheme = scheme_in;
  }
  if (modifier_conflicts_with_axis(modifier, axis)) {
    respond_error(
        fd, 400,
        "control_modifier cannot use D-pad up/down with the D-pad axis");
    return;
  }

  /* Optional PIN changes: clear_pin=1 removes it; a non-empty new_pin sets
   * it; otherwise the current value is kept (hashing a legacy plaintext PIN
   * during this save). Only the salted hash is written to config.ini. */
  std::string pin_hash = current.settings_pin_hash;
  std::string clear_pin, new_pin;
  const bool cleared =
      form_get(body, "clear_pin", clear_pin) &&
      (clear_pin == "1" || clear_pin == "true" || clear_pin == "on");
  if (cleared) {
    pin_hash.clear();
  } else if (form_get(body, "new_pin", new_pin) && !new_pin.empty()) {
    if (!valid_pin(new_pin)) {
      respond_error(fd, 400,
                    "new_pin must be 4-64 visible characters without spaces");
      return;
    }
    if (!g_store->hash_pin(new_pin, pin_hash)) {
      respond_error(fd, 500, "could not generate a PIN salt");
      return;
    }
  } else if (pin_hash.empty() && !current.settings_pin.empty()) {
    if (!g_store->hash_pin(current.settings_pin, pin_hash)) {
      respond_error(fd, 500, "could not generate a PIN salt");
      return;
    }
  }

  if (!g_store->write(ip, (int)step, scheme, modifier, axis, pin_hash,
                      output)) {
    respond_error(fd, 500, "could not write config.ini");
    return;
  }
  g_backend->request_reload();
  LOG_INFO(
      "ps5vol-web: config saved (output=%s, wiim=%s://%s, volume_step=%ld, "
      "modifier=%s, axis=%s, pin_set=%s)",
      output.empty() ? "wiim" : output.c_str(), scheme.c_str(), ip.c_str(),
      step, modifier.c_str(), axis.c_str(), pin_hash.empty() ? "no" : "yes");
  respond_json(fd, 200, "{\"ok\":true}");
}

void handle_post_volume(int fd, const std::string &body) {
  std::string action;
  if (!form_get(body, "action", action)) {
    respond_error(fd, 400, "missing action");
    return;
  }
  char token = 0;
  if (action == "up")
    token = 'D';
  else if (action == "down")
    token = 'U';
  else if (action == "mute" || action == "toggle_mute")
    token = 'M';
  else {
    respond_error(fd, 400, "action must be up, down or mute");
    return;
  }
  if (!g_backend->send_event(token)) {
    respond_error(fd, 503, "network worker is not ready");
    return;
  }
  respond_json(fd, 200, "{\"ok\":true}");
}

/* Returns the body offset after the blank line, or 0 if headers are not
 * complete yet. */
size_t find_header_end(const char *buf, size_t len) {
  if (len < 4) return 0;
  for (size_t i = 0; i + 3 < len; ++i) {
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
        buf[i + 3] == '\n')
      return i + 4;
  }
  return 0;
}

/* Per-source-IP throttle for wrong PINs. Missing PINs (the locked page polls
 * /api/config without one) are not counted; only supplied wrong values are. */
constexpr int kPinMaxFailures = 5;
constexpr int64_t kPinFailureWindowMs = 60 * 1000;
#ifdef PS5VOL_HOST_TESTS
constexpr int64_t kPinLockoutMs = 200;
#else
constexpr int64_t kPinLockoutMs = 15 * 1000;
#endif

struct PinThrottleEntry {
  bool used = false;
  uint32_t ip = 0;
  int failures = 0;
  int64_t window_start_ms = 0;
  int64_t locked_until_ms = 0;
};
PinThrottleEntry g_pin_throttle[8];
pthread_mutex_t g_pin_throttle_mu = PTHREAD_MUTEX_INITIALIZER;

PinThrottleEntry *pin_entry_locked(uint32_t ip, bool create, int64_t now) {
  PinThrottleEntry *empty = nullptr;
  PinThrottleEntry *oldest = nullptr;
  for (PinThrottleEntry &e : g_pin_throttle) {
    if (e.used && e.ip == ip) return &e;
    if (!e.used && !empty) empty = &e;
    if (e.used && (!oldest || e.window_start_ms < oldest->window_start_ms))
      oldest = &e;
  }
  if (!create) return nullptr;
  PinThrottleEntry *e = empty ? empty : oldest;
  *e = PinThrottleEntry{};
  e->used = true;
  e->ip = ip;
  e->window_start_ms = now;
  return e;
}

enum class PinCheckResult { Locked, Invalid, Ok };

/* Serializes lockout check, verification and accounting for one attempt so
 * parallel requests cannot exceed the failure budget before it is recorded. */
PinCheckResult pin_check_request(uint32_t ip, const ConfigValues &cfg,
                                 bool supplied, const std::string &supplied_pin,
                                 int64_t now) {
  pthread_mutex_lock(&g_pin_throttle_mu);
  PinThrottleEntry *e = pin_entry_locked(ip, false, now);
  if (e && e->locked_until_ms > now) {
    pthread_mutex_unlock(&g_pin_throttle_mu);
    return PinCheckResult::Locked;
  }
  if (supplied && g_store->verify_pin(cfg, supplied_pin)) {
    if (e) *e = PinThrottleEntry{};
    pthread_mutex_unlock(&g_pin_throttle_mu);
    return PinCheckResult::Ok;
  }
  if (supplied && !supplied_pin.empty()) {
    e = pin_entry_locked(ip, true, now);
    if (now - e->window_start_ms > kPinFailureWindowMs) {
      e->failures = 0;
      e->window_start_ms = now;
    }
    if (++e->failures >= kPinMaxFailures) {
      e->locked_until_ms = now + kPinLockoutMs;
      e->failures = 0;
      e->window_start_ms = now;
    }
  }
  pthread_mutex_unlock(&g_pin_throttle_mu);
  return PinCheckResult::Invalid;
}

/* Read at most len bytes before an absolute monotonic deadline.
 * Returns -2 on timeout, -1 on error/EOF, otherwise bytes read. */
ssize_t recv_with_deadline(int fd, char *buf, size_t len, int64_t deadline) {
  for (;;) {
    const int64_t left = deadline - monotonic_ms();
    if (left <= 0) return -2;
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, (int)(left > 1000 ? 1000 : left));
    if (pr == 0) continue;
    if (pr < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    const ssize_t n = recv(fd, buf, len, 0);
    if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
      continue;
    return n <= 0 ? -1 : n;
  }
}

void handle_connection(int fd) {
  timeval tv{};
  tv.tv_sec = kTimeoutSec;
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  uint32_t peer_ip = 0;
  sockaddr_in peer{};
  socklen_t peer_len = sizeof(peer);
  if (getpeername(fd, reinterpret_cast<sockaddr *>(&peer), &peer_len) == 0 &&
      peer.sin_family == AF_INET)
    peer_ip = peer.sin_addr.s_addr;

  const int64_t deadline = monotonic_ms() + kRequestDeadlineMs;
  char buf[kMaxHead + kMaxBody + 1];
  size_t got = 0;
  size_t header_end = 0;

  while (got < kMaxHead) {
    const ssize_t n =
        recv_with_deadline(fd, buf + got, kMaxHead - got, deadline);
    if (n == -2) {
      respond_error(fd, 408, "request timeout");
      return;
    }
    if (n < 0) return;
    got += (size_t)n;
    buf[got] = 0;
    header_end = find_header_end(buf, got);
    if (header_end != 0) break;
  }
  if (header_end == 0) {
    respond_error(fd, 400, "bad request");
    return;
  }

  char method[16] = {}, target[256] = {}, version[16] = {};
  const char *eol = strstr(buf, "\r\n");
  if (!eol) {
    respond_error(fd, 400, "bad request line");
    return;
  }
  const size_t first_eol = (size_t)(eol - buf);
  char first[320];
  size_t first_len =
      first_eol < sizeof(first) - 1 ? first_eol : sizeof(first) - 1;
  if (first_len > got) first_len = got;
  memcpy(first, buf, first_len);
  first[first_len] = 0;
  if (sscanf(first, "%15s %255s %15s", method, target, version) != 3 ||
      strncmp(version, "HTTP/", 5) != 0) {
    respond_error(fd, 400, "bad request line");
    return;
  }
  if (header_count(buf, header_end, "Host") > 1) {
    respond_error(fd, 400, "duplicate Host");
    return;
  }
  if (header_count(buf, header_end, "Content-Length") > 1) {
    respond_error(fd, 400, "duplicate Content-Length");
    return;
  }

  size_t body_len = 0;
  std::string content_len_text;
  const bool has_body_len =
      header_value(buf, header_end, "Content-Length", content_len_text);
  if (has_body_len && !parse_content_length(content_len_text, &body_len)) {
    respond_error(fd, 400, "invalid Content-Length");
    return;
  }
  if (has_body_len && body_len > kMaxBody) {
    respond_error(fd, 413, "request body too large");
    return;
  }
  const size_t already = got - header_end;
  if (has_body_len && body_len > already) {
    if (header_end + body_len > sizeof(buf) - 1) {
      respond_error(fd, 413, "request body too large");
      return;
    }
    while (got - header_end < body_len) {
      const ssize_t n = recv_with_deadline(
          fd, buf + got, header_end + body_len - got, deadline);
      if (n == -2) {
        respond_error(fd, 408, "request timeout");
        return;
      }
      if (n < 0) return;
      got += (size_t)n;
    }
  }
  const size_t actual_body = (got > header_end) ? (got - header_end) : 0;
  const size_t body_use =
      has_body_len && body_len < actual_body ? body_len : actual_body;
  std::string body(buf + header_end, body_use);
  buf[header_end] = 0; /* null-terminate headers for line parsing */

  char *query = strchr(target, '?');
  bool learn_start = false;
  if (query) {
    learn_start = strcmp(query + 1, "start=1") == 0;
    *query = 0;
  }

  std::string host_header;
  if (!header_value(buf, header_end, "Host", host_header) ||
      !host_allowed(host_header)) {
    respond_error(fd, 403, "host not allowed");
    return;
  }

  if ((strncmp(target, "/api/", 5) == 0 || strcmp(method, "POST") == 0 ||
       strcmp(method, "DELETE") == 0) &&
      !same_origin_post(buf, header_end)) {
    respond_error(fd, 403, "cross-origin request refused");
    return;
  }

  /* Optional PIN gate for every /api/ endpoint (the HTML page itself stays
   * readable so it can show the unlock prompt). Load the config once per
   * request and reuse it for /api/config. */
  ConfigValues api_cfg;
  if (strncmp(target, "/api/", 5) == 0) {
    const bool learn_request = strcmp(target, "/api/learn") == 0;
    const ConfigReadStatus status = g_store->load(api_cfg, learn_request);
    if (status == ConfigReadStatus::Error ||
        status == ConfigReadStatus::TooLarge) {
      /* If config.ini cannot be read we cannot check a PIN; allow the logs
       * endpoint so the page can still show diagnostics while it is repaired.
       */
      if (strcmp(method, "GET") == 0 && strcmp(target, "/api/logs") == 0) {
        respond_logs(fd);
        return;
      }
      respond_error(fd, 500,
                    status == ConfigReadStatus::TooLarge
                        ? "config.ini is too large"
                        : "could not read config.ini");
      return;
    }
    if (api_cfg.has_pin()) {
      if (header_count(buf, header_end, "X-PS5Vol-Pin") > 1) {
        respond_error(fd, 400, "duplicate PIN header");
        return;
      }
      const int64_t now = monotonic_ms();
      std::string supplied_pin;
      const bool supplied =
          header_value(buf, header_end, "X-PS5Vol-Pin", supplied_pin);
      const PinCheckResult pin_result =
          pin_check_request(peer_ip, api_cfg, supplied, supplied_pin, now);
      if (pin_result == PinCheckResult::Locked) {
        respond_error(fd, 429, "too many PIN attempts; try again later");
        return;
      }
      if (pin_result != PinCheckResult::Ok) {
        respond_error(fd, 401, "PIN required");
        return;
      }
    }
  }

  if (strcmp(method, "GET") == 0) {
    if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0) {
      respond(fd, 200, "text/html; charset=utf-8", g_page_cache.data(),
              g_page_cache.size());
    } else if (strcmp(target, "/api/config") == 0) {
      respond_config(fd, api_cfg);
    } else if (strcmp(target, "/api/learn") == 0) {
      respond_learn(fd, learn_start);
    } else if (strcmp(target, "/api/logs") == 0) {
      respond_logs(fd);
    } else if (strcmp(target, "/api/discover") == 0) {
      respond_discover(fd);
    } else if (strcmp(target, "/api/outputs") == 0) {
      respond_outputs(fd, api_cfg);
    } else if (strncmp(target, "/api/outputs/", 13) == 0) {
      respond_output_detail(fd, target + 13);
    } else {
      respond_error(fd, 404, "not found");
    }
    return;
  }
  if (strcmp(method, "POST") == 0) {
    if (strcmp(target, "/api/config") == 0) {
      handle_post_config(fd, body);
    } else if (strcmp(target, "/api/volume") == 0) {
      handle_post_volume(fd, body);
    } else if (strcmp(target, "/api/outputs/test") == 0) {
      handle_post_output_test(fd, body);
    } else if (strncmp(target, "/api/outputs/", 13) == 0) {
      const std::string rest = target + 13;
      std::string id_raw, action;
      if (split_output_action(rest, id_raw, action)) {
        if (action == "auth")
          handle_post_output_auth(fd, id_raw, body);
        else
          handle_post_output_pair(fd, id_raw, body);
      } else {
        handle_post_output_save(fd, rest, body);
      }
    } else {
      respond_error(fd, 404, "not found");
    }
    return;
  }
  if (strcmp(method, "DELETE") == 0) {
    if (strncmp(target, "/api/outputs/", 13) == 0) {
      const std::string rest = target + 13;
      std::string id_raw, action;
      if (split_output_action(rest, id_raw, action) && action == "auth")
        handle_delete_output_auth(fd, id_raw);
      else
        handle_delete_output(fd, api_cfg, rest);
    } else {
      respond_error(fd, 404, "not found");
    }
    return;
  }
  respond_error(fd, 405, "method not allowed");
}

void *client_thread(void *arg) {
  const int fd = (int)(intptr_t)arg;
  handle_connection(fd);
  close(fd);
  g_clients.fetch_sub(1);
  return nullptr;
}

int open_listener_socket() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  int one = 1;
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)g_port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
      listen(fd, 8) != 0) {
    const int err = errno;
    close(fd);
    errno = err;
    return -1;
  }
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  return fd;
}

int open_listener_retry() {
  int fd = -1;
  while (fd < 0) {
    fd = open_listener_socket();
    if (fd < 0) {
      LOG_WARN("ps5vol-web: cannot bind TCP %d errno=%d; retrying", g_port,
               errno);
      sleep(2);
    }
  }
  return fd;
}

void *server_thread(void *) {
  int fd = open_listener_retry();
  int64_t last_active_ms = monotonic_ms();
  LOG_INFO("ps5vol-web: settings page on http://<PS5-IP>:%d/", g_port);

  for (;;) {
    /* Poll so a listener invalidated by a network/rest-mode reset is
     * detected and recreated even if accept() would block forever. */
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, 5000);
    if (pr < 0) {
      if (errno == EINTR) continue;
      LOG_WARN("ps5vol-web: listener poll failed errno=%d; recreating", errno);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    if (pr == 0) {
      int type = 0;
      socklen_t type_len = sizeof(type);
      const bool invalid =
          getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_len) != 0 ||
          type != SOCK_STREAM;
      const int64_t now = monotonic_ms();
      if (invalid || now - last_active_ms >= 30000) {
        if (invalid) LOG_WARN("ps5vol-web: listener invalid; recreating");
        close(fd);
        fd = open_listener_retry();
        last_active_ms = monotonic_ms();
        if (invalid)
          LOG_INFO("ps5vol-web: settings page listening again on port %d",
                   g_port);
      }
      continue;
    }
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
      LOG_WARN("ps5vol-web: listener error revents=0x%x; recreating",
               (unsigned)pfd.revents);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    if (!(pfd.revents & POLLIN)) continue;
    const int client = accept(fd, nullptr, nullptr);
    if (client < 0) {
      if (errno == EINTR || errno == ECONNABORTED || errno == EPROTO ||
          errno == EAGAIN || errno == EWOULDBLOCK)
        continue;
      if (errno == EMFILE || errno == ENFILE) {
        LOG_WARN("ps5vol-web: accept fd limit errno=%d; retrying", errno);
        usleep(100 * 1000);
        continue;
      }
      const int err = errno;
      (void)err;
      LOG_WARN("ps5vol-web: accept failed errno=%d; recreating listener", err);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    last_active_ms = monotonic_ms();
    if (g_clients.fetch_add(1) >= kMaxClients) {
      g_clients.fetch_sub(1);
      close(client);
      continue;
    }
    pthread_t thread;
    if (pthread_create(
            &thread, nullptr, client_thread,
            reinterpret_cast<void *>(static_cast<intptr_t>(client))) == 0) {
      pthread_detach(thread);
    } else {
      g_clients.fetch_sub(1);
      close(client);
    }
  }
}

} // namespace

namespace ps5vol::host {

int settings_server_start(SettingsBackend &backend, ConfigStore &store) {
  g_backend = &backend;
  g_store = &store;
  g_page_cache = build_page();
  g_store->migrate_legacy_pin();
#ifdef PS5VOL_HOST_TESTS
  const char *port_env = getenv("PS5VOL_SETTINGS_PORT");
  if (port_env && *port_env) {
    const int port = atoi(port_env);
    if (port > 0 && port <= 65535) g_port = port;
  }
#endif
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, server_thread, nullptr);
  if (rc != 0) {
    LOG_ERROR("ps5vol-web: pthread_create failed rc=%d", rc);
    return rc;
  }
  pthread_detach(thread);
  return 0;
}

} // namespace ps5vol::host
