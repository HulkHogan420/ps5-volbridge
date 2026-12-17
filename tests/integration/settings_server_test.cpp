// SPDX-License-Identifier: GPL-3.0-or-later
#include "config_util.hpp"
#include "discover.hpp"
#include "home_tile.hpp"
#include "net_bridge.hpp"
#include "outputs/output_registry.hpp"
#include "outputs/profile_store.hpp"
#include "runtime_status.hpp"
#include "settings_server.hpp"
#include "version.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {

using ps5vol::host::OutputDescriptor;
using ps5vol::host::OutputPairResult;

bool g_tile_on = true;
bool g_tile_busy = false;
std::string g_tile_error = "failed: \"bad\"";
int g_reload_count = 0;
char g_last_event_sent = 0;
bool g_raw_capture_started = false;
int g_raw_capture_calls = 0;
int g_output_reloads = 0;
NetBridgeState g_state{};
std::vector<OutputDescriptor> g_outputs;

void write_file(const std::string &path, const std::string &text) {
  FILE *f = fopen(path.c_str(), "wb");
  assert(f);
  assert(fwrite(text.data(), 1, text.size(), f) == text.size());
  fclose(f);
}

std::string read_file(const std::string &path) {
  FILE *f = fopen(path.c_str(), "rb");
  assert(f);
  std::string out;
  char buf[1024];
  size_t n = 0;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
    out.append(buf, n);
  fclose(f);
  return out;
}

int find_free_port() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  assert(fd >= 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  assert(bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
  socklen_t len = sizeof(addr);
  assert(getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len) == 0);
  const int port = ntohs(addr.sin_port);
  close(fd);
  return port;
}

int connect_to(int port) {
  for (int attempt = 0; attempt < 100; ++attempt) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0) {
      sockaddr_in addr{};
      addr.sin_family = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      addr.sin_port = htons((uint16_t)port);
      if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
        timeval tv{};
        tv.tv_sec = 3;
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        return fd;
      }
      close(fd);
    }
    usleep(20000);
  }
  assert(false && "could not connect to settings server");
  return -1;
}

struct Response {
  int status = 0;
  std::string headers;
  std::string body;
};

Response raw_request(int port, const std::string &raw) {
  const int fd = connect_to(port);
  size_t sent = 0;
  while (sent < raw.size()) {
    const ssize_t n = send(fd, raw.data() + sent, raw.size() - sent, 0);
    assert(n > 0);
    sent += (size_t)n;
  }
  std::string all;
  char buf[2048];
  for (;;) {
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) break;
    all.append(buf, (size_t)n);
  }
  close(fd);
  Response r;
  const size_t line_end = all.find("\r\n");
  if (line_end != std::string::npos)
    sscanf(all.c_str(), "HTTP/%*s %d", &r.status);
  const size_t header_end = all.find("\r\n\r\n");
  if (header_end != std::string::npos) {
    r.headers = all.substr(0, header_end + 2);
    r.body = all.substr(header_end + 4);
  } else {
    r.headers = all;
  }
  return r;
}

Response request(int port, const std::string &method, const std::string &target,
                 const std::string &body = "",
                 const std::string &host = "DEFAULT",
                 const std::string &extra_headers = "",
                 bool add_content_length = true) {
  std::string raw = method + " " + target + " HTTP/1.1\r\n";
  if (host == "DEFAULT")
    raw += "Host: 127.0.0.1:" + std::to_string(port) + "\r\n";
  else if (!host.empty())
    raw += "Host: " + host + "\r\n";
  raw += extra_headers;
  if (add_content_length && (!body.empty() || method == "POST"))
    raw += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  raw += "\r\n";
  raw += body;
  return raw_request(port, raw);
}

int count_substr(const std::string &s, const std::string &needle) {
  int n = 0;
  size_t pos = 0;
  while ((pos = s.find(needle, pos)) != std::string::npos) {
    ++n;
    pos += needle.size();
  }
  return n;
}

bool has_tmp_file(const std::string &dir) {
  DIR *d = opendir(dir.c_str());
  assert(d);
  bool found = false;
  while (const dirent *e = readdir(d)) {
    if (strstr(e->d_name, ".tmp.")) found = true;
  }
  closedir(d);
  return found;
}

void fill_raw_state(RawInputState *out) {
  out->current_mask = 0;
  out->chord_mask = 1U << 10;
  out->completed_seq = 7;
  out->completed_age_ms = 50;
}

void init_net_state() {
  memset(&g_state, 0, sizeof(g_state));
  snprintf(g_state.wiim_ip, sizeof(g_state.wiim_ip), "192.168.1.50");
  snprintf(g_state.wiim_scheme, sizeof(g_state.wiim_scheme), "https");
  g_state.volume_step = 1;
  g_state.volume = 25;
  g_state.mute = 0;
  g_state.synced = true;
  g_state.last_sync_age_ms = 100;
  g_state.last_event = 'D';
  g_state.last_event_age_ms = 200;
  snprintf(g_state.last_error, sizeof(g_state.last_error),
           "send getPlayerStatus rc=-1");
  g_state.last_error_age_ms = 300;
}

class FakeSettingsBackend final : public ps5vol::host::SettingsBackend {
public:
  NetBridgeState net_state() override { return g_state; }
  void request_reload() override {
    ++g_reload_count;
    const char *path = getenv("PS5VOL_CONFIG_PATH");
    std::string text;
    if (path && ps5vol::web::read_config_file(path, text) ==
                    ps5vol::web::ConfigReadStatus::Ok) {
      const ps5vol::web::ConfigValues v = ps5vol::web::parse_config_text(text);
      snprintf(g_state.wiim_ip, sizeof(g_state.wiim_ip), "%s",
               v.wiim_ip.c_str());
      snprintf(g_state.wiim_scheme, sizeof(g_state.wiim_scheme), "%s",
               v.wiim_scheme.c_str());
      g_state.volume_step = v.volume_step;
    }
  }
  void arm_raw_capture(bool start, RawInputState *snapshot) override {
    ++g_raw_capture_calls;
    if (start) g_raw_capture_started = true;
    if (snapshot) fill_raw_state(snapshot);
  }
  bool send_event(char event) override {
    g_last_event_sent = event;
    return true;
  }
  std::string discover_json(int) override {
    return "[{\"ip\":\"192.168.1.50\",\"name\":\"Test\","
           "\"model\":\"WiiM Amp\",\"manufacturer\":\"Linkplay\","
           "\"uuid\":\"abc\",\"matches\":[{\"id\":\"wiim\","
           "\"name\":\"WiiM / Linkplay\",\"builtin\":true}]}]";
  }
  ps5vol::RuntimeStatus runtime_status() override {
    ps5vol::RuntimeStatus status;
    status.watcher_online = true;
    status.shell_pid = 58;
    status.watcher_pid = 58;
    status.inject_failures = 0;
    status.inject_gave_up = false;
    return status;
  }
  HomeTileState tile_state() override {
    HomeTileState tile;
    tile.on = g_tile_on;
    tile.busy = g_tile_busy;
    tile.error = g_tile_error;
    return tile;
  }
  std::vector<OutputDescriptor> list_outputs() override { return g_outputs; }
  void reload_outputs() override {
    ++g_output_reloads;
    g_outputs.clear();
    OutputDescriptor wiim;
    wiim.id = "wiim";
    wiim.display_name = "WiiM";
    wiim.builtin = true;
    wiim.capabilities.supports_mute = true;
    wiim.capabilities.supports_discovery = true;
    g_outputs.push_back(wiim);
    OutputDescriptor vizio;
    vizio.id = "vizio";
    vizio.display_name = "Vizio SmartCast";
    vizio.builtin = true;
    vizio.capabilities.supports_mute = true;
    vizio.credential_keys = {"auth_token"};
    vizio.supports_pairing = true;
    g_outputs.push_back(vizio);
    std::vector<ps5vol::host::ProfileLoadError> errors;
    const auto profiles = ps5vol::host::load_output_profiles(
        ps5vol::host::output_profiles_dir(), errors);
    for (const auto &profile : profiles) {
      OutputDescriptor desc;
      desc.id = "custom:" + profile.id;
      desc.display_name = profile.name;
      desc.builtin = false;
      desc.capabilities.builtin = false;
      desc.capabilities.supports_mute = profile.has_mute_commands();
      g_outputs.push_back(desc);
    }
  }
  ps5vol::host::OutputProbeResult
  probe_output(const ps5vol::host::OutputProfile &profile,
               const ps5vol::host::OutputConfig &cfg) override {
    ps5vol::host::OutputProbeResult result;
    if (cfg.ip != "192.168.1.50") {
      result.error = "unreachable";
      return result;
    }
    result.ok = true;
    result.volume = profile.volume_min == 0 ? 42 : 7;
    result.mute = 1;
    return result;
  }
  OutputPairResult pair_output(const std::string &id, const std::string &ip,
                               const std::string &pin) override {
    OutputPairResult result;
    if (id != "vizio") {
      result.error = "pairing is not supported by this output";
      return result;
    }
    if (ip != "192.168.1.50") {
      result.error = "unreachable";
      return result;
    }
    if (pin.empty()) {
      result.need_pin = true;
      result.message = "enter TV PIN";
      return result;
    }
    result.ok = true;
    result.message = "paired";
    result.credentials["auth_token"] = "token-from-tv";
    return result;
  }
};

FakeSettingsBackend g_backend;

/* Runs settings_server_start() in a throwaway child so the one-time startup
 * legacy-PIN migration is exercised without starting a second server in the
 * main test process. */
std::string run_startup_migration(const std::string &cfg) {
  const int port = find_free_port();
  const std::string port_text = std::to_string(port);
  setenv("PS5VOL_CONFIG_PATH", cfg.c_str(), 1);
  setenv("PS5VOL_SETTINGS_PORT", port_text.c_str(), 1);
  const pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    if (ps5vol::host::settings_server_start(g_backend,
                                            ps5vol::host::config_store()) != 0)
      _exit(2);
    for (;;)
      pause();
  }
  std::string text;
  for (int i = 0; i < 100; ++i) {
    usleep(20 * 1000);
    text = read_file(cfg);
    if (text.find("settings_pin_hash=pbkdf2-sha256$") != std::string::npos &&
        text.find("settings_pin=") == std::string::npos)
      break;
  }
  kill(pid, SIGKILL);
  int status = 0;
  assert(waitpid(pid, &status, 0) == pid);
  return text;
}

void test_startup_pin_migration() {
  char dir_tmpl[] = "/tmp/ps5vol-pin-migrate-XXXXXX";
  char *dir = mkdtemp(dir_tmpl);
  assert(dir);
  const std::string dir_path = dir;
  const std::string cfg = dir_path + "/config.ini";

  write_file(cfg, "# legacy comment\n"
                  "wiim_ip=192.168.1.60\n"
                  "volume_step=3\n"
                  "wiim_scheme=http\n"
                  "control_modifier=r3\n"
                  "control_axis=right_y\n"
                  "settings_pin=legacy1\n");
  std::string text = run_startup_migration(cfg);
  assert(text.find("# legacy comment\n") == 0);
  assert(text.find("settings_pin=legacy1") == std::string::npos);
  assert(text.find("settings_pin_hash=pbkdf2-sha256$") != std::string::npos);
  {
    const ps5vol::web::ConfigValues migrated =
        ps5vol::web::parse_config_text(text);
    assert(migrated.settings_pin.empty());
    assert(ps5vol::web::verify_config_pin(migrated, "legacy1"));
    assert(migrated.volume_step == 3 && migrated.wiim_scheme == "http");
  }

  // If a valid hash and a stale plaintext line coexist, keep the hash and
  // remove the plaintext entry.
  uint8_t salt[16] = {};
  for (size_t i = 0; i < sizeof(salt); ++i)
    salt[i] = static_cast<uint8_t>(i + 1);
  const std::string hash = ps5vol::web::encode_pin_hash("hashedpin", salt, 64);
  write_file(cfg, "# mixed comment\n"
                  "wiim_ip=192.168.1.60\n"
                  "volume_step=1\n"
                  "settings_pin=staleplain\n"
                  "settings_pin_hash=" +
                      hash + "\n");
  text = run_startup_migration(cfg);
  assert(text.find("# mixed comment\n") == 0);
  assert(text.find("settings_pin=staleplain") == std::string::npos);
  assert(text.find("settings_pin_hash=" + hash + "\n") != std::string::npos);
  {
    const ps5vol::web::ConfigValues migrated =
        ps5vol::web::parse_config_text(text);
    assert(migrated.settings_pin.empty());
    assert(migrated.settings_pin_hash == hash);
    assert(ps5vol::web::verify_config_pin(migrated, "hashedpin"));
  }

  unlink(cfg.c_str());
  rmdir(dir_path.c_str());
}

} // namespace

int main() {
  test_startup_pin_migration();
  char dir_tmpl[] = "/tmp/ps5vol-settings-XXXXXX";
  char *dir = mkdtemp(dir_tmpl);
  assert(dir);
  const std::string dir_path = dir;
  const std::string cfg = dir_path + "/config.ini";
  write_file(cfg, "# keep this comment\n"
                  "wiim_ip=192.168.1.50\n"
                  "volume_step=1\n"
                  "wiim_scheme=https\n"
                  "control_modifier=r3\n"
                  "control_axis=right_y\n"
                  "future_setting=keep-me\n");
  const int port = find_free_port();
  setenv("PS5VOL_CONFIG_PATH", cfg.c_str(), 1);
  const std::string outputs_dir = dir_path + "/outputs";
  setenv("PS5VOL_OUTPUTS_DIR", outputs_dir.c_str(), 1);
  const std::string creds_path = dir_path + "/credentials.json";
  setenv("PS5VOL_CREDENTIALS_PATH", creds_path.c_str(), 1);
  const std::string port_text = std::to_string(port);
  setenv("PS5VOL_SETTINGS_PORT", port_text.c_str(), 1);
  init_net_state();
  g_backend.reload_outputs();
  assert(ps5vol::host::settings_server_start(
             g_backend, ps5vol::host::config_store()) == 0);

  // Static page and headers.
  Response r = request(port, "GET", "/");
  assert(r.status == 200);
  assert(r.headers.find("X-Frame-Options: DENY") != std::string::npos);
  assert(r.headers.find("Content-Security-Policy:") != std::string::npos);
  assert(r.body.find("id=\"wiim_scheme\"") != std::string::npos);
  assert(r.body.find("var BUTTONS = [{bit:0x400") != std::string::npos);
  assert(r.body.find("__BUTTONS__") == std::string::npos);

  // Config + diagnostics fields.
  r = request(port, "GET", "/api/config");
  assert(r.status == 200);
  assert(r.body.find(std::string("\"version\":\"") + ps5vol::kVersion + "\"") !=
         std::string::npos);
  assert(r.body.find("\"output\":\"wiim\"") != std::string::npos);
  assert(r.body.find("\"wiim_ip\":\"192.168.1.50\"") != std::string::npos);
  assert(r.body.find("\"wiim_scheme\":\"https\"") != std::string::npos);
  assert(r.body.find("\"volume_step\":1") != std::string::npos);
  assert(r.body.find("\"applied_wiim_ip\":\"192.168.1.50\"") !=
         std::string::npos);
  assert(r.body.find("\"applied_wiim_scheme\":\"https\"") != std::string::npos);
  assert(r.body.find("\"applied_volume_step\":1") != std::string::npos);
  assert(r.body.find("\"watcher_online\":true") != std::string::npos);
  assert(r.body.find("\"watcher_pid\":58") != std::string::npos);
  assert(r.body.find("\"tile_error\":\"failed: \\\"bad\\\"\"") !=
         std::string::npos);
  assert(r.body.find("\"last_event\":68") != std::string::npos);
  assert(r.body.find("\"last_error\":\"send getPlayerStatus rc=-1\"") !=
         std::string::npos);

  // Configured values drive form fields even while the worker still reports
  // the previous applied endpoint/step.
  snprintf(g_state.wiim_ip, sizeof(g_state.wiim_ip), "192.168.1.99");
  snprintf(g_state.wiim_scheme, sizeof(g_state.wiim_scheme), "http");
  g_state.volume_step = 7;
  r = request(port, "GET", "/api/config");
  assert(r.status == 200);
  assert(r.body.find("\"wiim_ip\":\"192.168.1.50\"") != std::string::npos);
  assert(r.body.find("\"wiim_scheme\":\"https\"") != std::string::npos);
  assert(r.body.find("\"volume_step\":1") != std::string::npos);
  assert(r.body.find("\"applied_wiim_ip\":\"192.168.1.99\"") !=
         std::string::npos);
  assert(r.body.find("\"applied_wiim_scheme\":\"http\"") != std::string::npos);
  assert(r.body.find("\"applied_volume_step\":7") != std::string::npos);
  init_net_state();

  // Host and CSRF checks.
  assert(request(port, "GET", "/api/config", "", "evil.example").status == 403);
  assert(request(port, "GET", "/api/config", "", "").status == 403);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&volume_step=5", "DEFAULT",
                 "Origin: http://evil.example\r\n")
             .status == 403);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&volume_step=5", "DEFAULT",
                 "Sec-Fetch-Site: cross-site\r\n")
             .status == 403);

  // Valid save preserves unknown keys/comments and sets mode 0600.
  const std::string save_body =
      "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
      "&control_modifier=l1%2Br1&control_axis=dpad&new_pin=secret1"
      "&output=wiim";
  r = request(port, "POST", "/api/config", save_body);
  assert(r.status == 200);
  assert(g_reload_count > 0);
  std::string text = read_file(cfg);
  assert(text.find("# keep this comment\n") != std::string::npos);
  assert(text.find("future_setting=keep-me\n") != std::string::npos);
  assert(text.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(text.find("wiim_scheme=http\n") != std::string::npos);
  assert(text.find("volume_step=5\n") != std::string::npos);
  assert(text.find("control_modifier=l1+r1\n") != std::string::npos);
  assert(text.find("control_axis=dpad\n") != std::string::npos);
  assert(text.find("output=wiim\n") != std::string::npos);
  assert(text.find("settings_pin=secret1") == std::string::npos);
  assert(text.find("settings_pin_hash=pbkdf2-sha256$") != std::string::npos);
  {
    const ps5vol::web::ConfigValues saved =
        ps5vol::web::parse_config_text(text);
    assert(saved.settings_pin.empty());
    assert(saved.has_pin());
    assert(ps5vol::web::verify_config_pin(saved, "secret1"));
    assert(!ps5vol::web::verify_config_pin(saved, "wrong"));
  }
  struct stat st {};
  assert(stat(cfg.c_str(), &st) == 0);
  assert((st.st_mode & 0777) == 0600);
  assert(!has_tmp_file(dir_path));

  // PIN gate.
  assert(request(port, "GET", "/api/config").status == 401);
  assert(request(port, "GET", "/api/config", "", "DEFAULT",
                 "X-PS5Vol-Pin: wrong\r\n")
             .status == 401);
  r = request(port, "GET", "/api/config", "", "DEFAULT",
              "X-PS5Vol-Pin: secret1\r\n");
  assert(r.status == 200);
  assert(r.body.find("\"pin_set\":true") != std::string::npos);
  assert(r.body.find("\"wiim_scheme\":\"http\"") != std::string::npos);
  assert(r.body.find("\"control_modifier\":\"l1+r1\"") != std::string::npos);
  assert(request(port, "GET", "/").status == 200);

  // Volume endpoint and validation.
  assert(request(port, "POST", "/api/volume", "action=up").status == 401);
  const std::string pin_hdr = "X-PS5Vol-Pin: secret1\r\n";
  r = request(port, "POST", "/api/volume", "action=up", "DEFAULT", pin_hdr);
  assert(r.status == 200 && g_last_event_sent == 'D');
  r = request(port, "POST", "/api/volume", "action=down", "DEFAULT", pin_hdr);
  assert(r.status == 200 && g_last_event_sent == 'U');
  r = request(port, "POST", "/api/volume", "action=mute", "DEFAULT", pin_hdr);
  assert(r.status == 200 && g_last_event_sent == 'M');
  assert(request(port, "POST", "/api/volume", "action=bad", "DEFAULT", pin_hdr)
             .status == 400);

  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
                 "&control_modifier=up&control_axis=dpad",
                 "DEFAULT", pin_hdr)
             .status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
                 "&output=bad%2Fid",
                 "DEFAULT", pin_hdr)
             .status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=ftp&volume_step=5",
                 "DEFAULT", pin_hdr)
             .status == 400);

  // Invalid Content-Length is rejected.
  assert(raw_request(
             port, "POST /api/config HTTP/1.1\r\nHost: 127.0.0.1:" + port_text +
                       "\r\nX-PS5Vol-Pin: secret1\r\n"
                       "Content-Length: 5abc\r\n\r\n")
             .status == 400);

  // PIN throttle: 5 wrong supplied PINs -> 429 even with the right one, then
  // recovers after the short host-test lockout.
  for (int i = 0; i < 5; ++i) {
    assert(request(port, "GET", "/api/config", "", "DEFAULT",
                   "X-PS5Vol-Pin: nope\r\n")
               .status == 401);
  }
  assert(request(port, "GET", "/api/config", "", "DEFAULT", pin_hdr).status ==
         429);
  usleep(300 * 1000);
  assert(request(port, "GET", "/api/config", "", "DEFAULT", pin_hdr).status ==
         200);

  // Clear PIN.
  r = request(port, "POST", "/api/config",
              "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
              "&control_modifier=l1%2Br1&control_axis=dpad&clear_pin=1",
              "DEFAULT", pin_hdr);
  assert(r.status == 200);
  assert(read_file(cfg).find("settings_pin") == std::string::npos);
  assert(request(port, "GET", "/api/config").status == 200);

  // Duplicate headers and embedded NUL input are rejected.
  assert(raw_request(port, "GET /api/config HTTP/1.1\r\nHost: 127.0.0.1:" +
                               port_text + "\r\nHost: evil.example\r\n\r\n")
             .status == 400);
  assert(raw_request(
             port, "POST /api/config HTTP/1.1\r\nHost: 127.0.0.1:" + port_text +
                       "\r\nContent-Length: 0\r\n"
                       "Content-Length: 0\r\n\r\n")
             .status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&volume_step=5", "DEFAULT",
                 "Origin: http://127.0.0.1:" + port_text +
                     "\r\nOrigin: http://evil.example\r\n")
             .status == 403);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60%00x&wiim_scheme=http&volume_step=5",
                 "DEFAULT", "")
             .status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5%00x",
                 "DEFAULT", "")
             .status == 400);

  // An oversized config is not overwritten by a save.
  const std::string saved_cfg = read_file(cfg);
  write_file(cfg, std::string(ps5vol::web::kConfigMaxBytes + 10, 'x'));
  r = request(port, "GET", "/api/config");
  assert(r.status == 500);
  assert(r.body.find("config.ini is too large") != std::string::npos);
  r = request(port, "POST", "/api/config",
              "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5");
  assert(r.status == 500);
  assert(r.body.find("config.ini is too large") != std::string::npos);
  assert(request(port, "GET", "/api/logs").status == 200);
  assert(read_file(cfg).size() == ps5vol::web::kConfigMaxBytes + 10);
  write_file(cfg, saved_cfg);

  // Concurrent config saves must not corrupt or lose managed keys.
  std::atomic<int> ok_count{0};
  auto worker = [&](int base) {
    for (int i = 0; i < 12; ++i) {
      const int step = base + (i % 2);
      const std::string body =
          "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=" +
          std::to_string(step) + "&control_modifier=l1%2Br1&control_axis=dpad";
      if (request(port, "POST", "/api/config", body).status == 200) ++ok_count;
    }
  };
  std::thread t1(worker, 3);
  std::thread t2(worker, 7);
  t1.join();
  t2.join();
  assert(ok_count.load() == 24);
  text = read_file(cfg);
  assert(count_substr(text, "volume_step=") == 1);
  assert(count_substr(text, "wiim_ip=") == 1);
  assert(text.find("future_setting=keep-me\n") != std::string::npos);
  assert(!has_tmp_file(dir_path));
  assert(request(port, "GET", "/api/config").status == 200);

  // Slowloris: an incomplete request gets a timed-out response quickly.
  {
    const int fd = connect_to(port);
    const std::string partial =
        "GET /api/config HTTP/1.1\r\nHost: 127.0.0.1:" + port_text + "\r\n";
    assert(send(fd, partial.data(), partial.size(), 0) ==
           (ssize_t)partial.size());
    std::string reply;
    char buf[512];
    for (;;) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      reply.append(buf, (size_t)n);
    }
    close(fd);
    assert(reply.find("408 Request Timeout") != std::string::npos);
  }

  // Remaining API endpoints and method/route errors.
  r = request(port, "GET", "/api/logs");
  assert(r.status == 200 && r.body.find("\"host\":") != std::string::npos);
  r = request(port, "GET", "/api/learn");
  assert(r.status == 200 &&
         r.body.find("\"completed_seq\":7") != std::string::npos);
  g_raw_capture_started = false;
  r = request(port, "GET", "/api/learn?start=1");
  assert(r.status == 200 && g_raw_capture_started);
  r = request(port, "GET", "/api/discover");
  assert(r.status == 200 &&
         r.body.find("\"ip\":\"192.168.1.50\"") != std::string::npos);
  assert(r.body.find("\"matches\":[{\"id\":\"wiim\"") != std::string::npos);
  assert(request(port, "GET", "/missing").status == 404);
  assert(request(port, "PUT", "/api/config").status == 405);

  // Output listing and custom profile CRUD/test API.
  const std::string profile_json =
      "{\n"
      "  \"schema\": 1,\n"
      "  \"id\": \"test-amp\",\n"
      "  \"name\": \"Test Amp\",\n"
      "  \"status\": {\"path\": \"/status\", "
      "\"volume\": {\"type\": \"json\", \"path\": \"volume\"}, "
      "\"mute\": {\"type\": \"json\", \"path\": \"muted\"}},\n"
      "  \"commands\": {\n"
      "    \"volume_up\": [{\"path\": \"/up\"}],\n"
      "    \"volume_down\": [{\"path\": \"/down\"}]\n"
      "  }\n"
      "}\n";
  r = request(port, "GET", "/api/outputs");
  assert(r.status == 200);
  assert(r.body.find("\"active\":\"wiim\"") != std::string::npos);
  assert(r.body.find("\"id\":\"wiim\"") != std::string::npos);
  r = request(port, "GET", "/api/outputs/wiim");
  assert(r.status == 200 && r.body.find("\"raw\":null") != std::string::npos);

  auto probe_body = [&](const std::string &ip) {
    return "{\"ip\":\"" + ip +
           "\",\"scheme\":\"http\",\"port\":0,\"step\":1,\"profile\":" +
           profile_json + "}";
  };
  r = request(port, "POST", "/api/outputs/test", probe_body("192.168.1.50"));
  assert(r.status == 200);
  assert(r.body.find("\"ok\":true") != std::string::npos);
  assert(r.body.find("\"volume\":42") != std::string::npos);
  assert(r.body.find("\"mute\":1") != std::string::npos);
  assert(request(port, "POST", "/api/outputs/test", probe_body("192.168.1.51"))
             .status == 502);
  assert(request(port, "POST", "/api/outputs/test",
                 "{\"ip\":\"bad\",\"profile\":" + profile_json + "}")
             .status == 400);
  assert(request(port, "POST", "/api/outputs/test",
                 "{\"ip\":\"192.168.1.50\",\"profile\":\"{bad\"}")
             .status == 400);

  const int reloads_before = g_output_reloads;
  r = request(port, "POST", "/api/outputs/custom:test-amp", profile_json);
  assert(r.status == 200);
  assert(g_output_reloads == reloads_before + 1);
  struct stat out_st {};
  assert(stat((outputs_dir + "/test-amp.json").c_str(), &out_st) == 0);
  assert((out_st.st_mode & 0777) == 0600);
  r = request(port, "GET", "/api/outputs");
  assert(r.status == 200);
  assert(r.body.find("\"id\":\"custom:test-amp\"") != std::string::npos);
  r = request(port, "GET", "/api/outputs/test-amp");
  assert(r.status == 200 && r.body.find("test-amp") != std::string::npos);
  assert(r.body.find("\"raw\":\"") != std::string::npos);
  assert(
      request(port, "POST", "/api/outputs/custom:other", profile_json).status ==
      400);
  assert(request(port, "DELETE", "/api/outputs/wiim").status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
                 "&output=custom:test-amp")
             .status == 200);
  assert(request(port, "DELETE", "/api/outputs/custom:test-amp").status == 409);
  assert(request(port, "DELETE", "/api/outputs/custom:test-amp", "", "DEFAULT",
                 "Origin: http://evil.example\r\n")
             .status == 403);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
                 "&output=unknown-amp")
             .status == 400);
  assert(request(port, "POST", "/api/config",
                 "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
                 "&output=wiim")
             .status == 200);
  assert(g_output_reloads == reloads_before + 1); /* delete only below */
  r = request(port, "DELETE", "/api/outputs/custom:test-amp");
  assert(r.status == 200);
  assert(g_output_reloads == reloads_before + 2);
  assert(stat((outputs_dir + "/test-amp.json").c_str(), &out_st) != 0);
  assert(request(port, "GET", "/api/outputs/custom:test-amp").status == 404);
  r = request(port, "GET", "/api/outputs");
  assert(r.body.find("custom:test-amp") == std::string::npos);

  // Built-in output credentials and pairing API.
  r = request(port, "GET", "/api/outputs");
  assert(r.body.find("\"id\":\"vizio\"") != std::string::npos);
  assert(r.body.find("\"supports_pairing\":true") != std::string::npos);
  assert(r.body.find("\"credential_keys\":[\"auth_token\"]") !=
         std::string::npos);
  r = request(port, "POST", "/api/outputs/vizio/auth",
              "{\"auth_token\":\"secret-token\"}");
  assert(r.status == 200);
  struct stat cred_st {};
  assert(stat(creds_path.c_str(), &cred_st) == 0);
  assert((cred_st.st_mode & 0777) == 0600);
  r = request(port, "GET", "/api/outputs");
  assert(r.body.find("\"auth_set\":[\"auth_token\"]") != std::string::npos);
  assert(r.body.find("secret-token") == std::string::npos);
  assert(request(port, "DELETE", "/api/outputs/vizio/auth").status == 200);
  r = request(port, "GET", "/api/outputs/vizio");
  assert(r.status == 200 &&
         r.body.find("\"auth_set\":[]") != std::string::npos);
  r = request(port, "POST", "/api/outputs/vizio/pair",
              "{\"ip\":\"192.168.1.50\",\"pin\":\"\"}");
  assert(r.status == 200 &&
         r.body.find("\"need_pin\":true") != std::string::npos);
  r = request(port, "POST", "/api/outputs/vizio/pair",
              "{\"ip\":\"192.168.1.50\",\"pin\":\"1234\"}");
  assert(r.status == 200 &&
         r.body.find("\"need_pin\":false") != std::string::npos);
  r = request(port, "GET", "/api/outputs");
  assert(r.body.find("\"auth_set\":[\"auth_token\"]") != std::string::npos);
  assert(request(port, "POST", "/api/outputs/vizio/pair",
                 "{\"ip\":\"bad\",\"pin\":\"1234\"}")
             .status == 400);
  assert(request(port, "POST", "/api/outputs/wiim/pair",
                 "{\"ip\":\"192.168.1.50\"}")
             .status == 400);
  assert(request(port, "DELETE", "/api/outputs/vizio/auth").status == 200);

  // A legacy plaintext PIN still unlocks the page and is migrated to a salted
  // hash on the next config save.
  write_file(cfg, "# legacy config\n"
                  "wiim_ip=192.168.1.60\n"
                  "volume_step=5\n"
                  "wiim_scheme=http\n"
                  "control_modifier=l1+r1\n"
                  "control_axis=dpad\n"
                  "settings_pin=legacy1\n");
  assert(request(port, "GET", "/api/config").status == 401);
  r = request(port, "GET", "/api/config", "", "DEFAULT",
              "X-PS5Vol-Pin: legacy1\r\n");
  assert(r.status == 200 &&
         r.body.find("\"pin_set\":true") != std::string::npos);
  r = request(port, "POST", "/api/config",
              "wiim_ip=192.168.1.60&wiim_scheme=http&volume_step=5"
              "&control_modifier=l1%2Br1&control_axis=dpad",
              "DEFAULT", "X-PS5Vol-Pin: legacy1\r\n");
  assert(r.status == 200);
  const std::string migrated = read_file(cfg);
  assert(migrated.find("# legacy config\n") == 0);
  assert(migrated.find("settings_pin=legacy1") == std::string::npos);
  assert(migrated.find("settings_pin_hash=pbkdf2-sha256$") !=
         std::string::npos);
  assert(request(port, "GET", "/api/config").status == 401);
  r = request(port, "GET", "/api/config", "", "DEFAULT",
              "X-PS5Vol-Pin: legacy1\r\n");
  assert(r.status == 200);

  unlink(cfg.c_str());
  rmdir(dir_path.c_str());
  printf("settings server integration tests passed\n");
  return 0;
}
