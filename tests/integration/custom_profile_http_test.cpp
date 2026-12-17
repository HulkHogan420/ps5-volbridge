// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/http_profile_output.hpp"
#include "outputs/posix_http_transport.hpp"
#include "outputs/profile.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace ps5vol::host;

namespace {

struct RequestRecord {
  std::string method;
  std::string path;
  std::string body;
  std::map<std::string, std::string> headers;
};

std::string lower_ascii(std::string s) {
  for (char &c : s)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}

class MockAmpServer {
public:
  MockAmpServer() {
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    assert(listen_fd_ >= 0);
    int one = 1;
    (void)setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    assert(bind(listen_fd_, reinterpret_cast<sockaddr *>(&addr),
                sizeof(addr)) == 0);
    assert(listen(listen_fd_, 8) == 0);
    socklen_t len = sizeof(addr);
    assert(getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&addr), &len) ==
           0);
    port_ = ntohs(addr.sin_port);
    thread_ = std::thread([this]() { loop(); });
  }

  ~MockAmpServer() {
    stop_.store(true);
    thread_.join();
    close(listen_fd_);
  }

  int port() const { return port_; }

  void set_state(int volume, int mute) {
    std::lock_guard<std::mutex> lock(mu_);
    volume_ = volume;
    mute_ = mute;
  }
  int volume() {
    std::lock_guard<std::mutex> lock(mu_);
    return volume_;
  }
  int mute() {
    std::lock_guard<std::mutex> lock(mu_);
    return mute_;
  }
  void set_fail_status(bool fail) {
    std::lock_guard<std::mutex> lock(mu_);
    fail_status_ = fail;
  }
  std::vector<RequestRecord> requests() {
    std::lock_guard<std::mutex> lock(mu_);
    return requests_;
  }

private:
  int listen_fd_ = -1;
  int port_ = 0;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mu_;
  int volume_ = 25;
  int mute_ = 0;
  bool fail_status_ = false;
  std::vector<RequestRecord> requests_;

  static void send_all(int fd, const std::string &data) {
    size_t sent = 0;
    while (sent < data.size()) {
      const ssize_t n =
          send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
      if (n <= 0) break;
      sent += static_cast<size_t>(n);
    }
  }

  static int parse_jsonish_int(const std::string &body, size_t start = 0) {
    size_t i = start;
    while (i < body.size() &&
           !std::isdigit(static_cast<unsigned char>(body[i])))
      ++i;
    int value = 0;
    bool any = false;
    while (i < body.size() &&
           std::isdigit(static_cast<unsigned char>(body[i]))) {
      any = true;
      value = value * 10 + (body[i] - '0');
      ++i;
    }
    return any ? value : -1;
  }

  void reply(int fd, int status, const std::string &body) {
    const char *reason = status == 200 ? "OK" : "Error";
    std::string head = "HTTP/1.0 " + std::to_string(status) + " " + reason +
                       "\r\nContent-Type: application/json\r\n"
                       "Content-Length: " +
                       std::to_string(body.size()) +
                       "\r\nConnection: close\r\n\r\n";
    send_all(fd, head + body);
  }

  void handle(int fd) {
    std::string raw;
    char buf[1024];
    while (raw.find("\r\n\r\n") == std::string::npos) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) return;
      raw.append(buf, static_cast<size_t>(n));
      if (raw.size() > 16384) return;
    }
    const size_t header_end = raw.find("\r\n\r\n");
    const std::string head = raw.substr(0, header_end);
    const size_t first_eol = head.find("\r\n");
    const std::string first = head.substr(0, first_eol);
    char method[16] = {}, path[256] = {};
    assert(sscanf(first.c_str(), "%15s %255s", method, path) == 2);
    RequestRecord rec;
    rec.method = method;
    rec.path = path;
    size_t pos = first_eol == std::string::npos ? head.size() : first_eol + 2;
    size_t content_length = 0;
    while (pos < head.size()) {
      const size_t eol = head.find("\r\n", pos);
      const std::string line = head.substr(
          pos, eol == std::string::npos ? head.size() - pos : eol - pos);
      const size_t colon = line.find(':');
      if (colon != std::string::npos) {
        std::string name = line.substr(0, colon);
        size_t a = colon + 1;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t'))
          ++a;
        std::string value = line.substr(a);
        rec.headers[lower_ascii(name)] = value;
        if (lower_ascii(name) == "content-length")
          content_length =
              static_cast<size_t>(std::strtoul(value.c_str(), nullptr, 10));
      }
      if (eol == std::string::npos) break;
      pos = eol + 2;
    }
    std::string body = raw.substr(header_end + 4);
    while (body.size() < content_length) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      body.append(buf, static_cast<size_t>(n));
    }
    rec.body = body.substr(0, content_length);

    std::lock_guard<std::mutex> lock(mu_);
    requests_.push_back(rec);
    if (rec.method == "GET" && rec.path == "/api/status") {
      if (fail_status_) {
        reply(fd, 500, "{\"error\":\"fail\"}");
        return;
      }
      const bool muted = mute_ != 0;
      reply(fd, 200,
            "{\"volume\":" + std::to_string(volume_) +
                ",\"muted\":" + (muted ? "true" : "false") +
                ",\"data\":{\"level\":" + std::to_string(volume_) +
                ",\"muted\":" + (muted ? "true" : "false") + "}}");
      return;
    }
    if (rec.method == "GET" && rec.path == "/status-text") {
      reply(fd, 200,
            "volume=" + std::to_string(volume_) +
                ";mute=" + std::to_string(mute_) + ";");
      return;
    }
    if (rec.method == "POST" && rec.path == "/api/volume") {
      const size_t key = body.find("volume");
      const int target =
          parse_jsonish_int(body, key == std::string::npos ? 0 : key);
      if (target < 0) {
        reply(fd, 400, "{\"error\":\"bad volume\"}");
        return;
      }
      volume_ = target > 100 ? 100 : target;
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    if (rec.method == "POST" && rec.path == "/api/mute") {
      if (body.find("true") != std::string::npos || body == "1" ||
          body.find("\"muted\":1") != std::string::npos) {
        mute_ = 1;
      } else {
        mute_ = 0;
      }
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    if (rec.method == "POST" && rec.path == "/api/unmute") {
      mute_ = 0;
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    if (rec.method == "POST" && rec.path == "/api/level") {
      const int target = parse_jsonish_int(body);
      if (target < 0) {
        reply(fd, 400, "{\"error\":\"bad level\"}");
        return;
      }
      volume_ = target > 200 ? 200 : target;
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    if (rec.method == "POST" && rec.path.rfind("/volume?value=", 0) == 0) {
      const int target = parse_jsonish_int(rec.path, 14);
      if (target < 0) {
        reply(fd, 400, "{\"error\":\"bad volume\"}");
        return;
      }
      volume_ = target > 100 ? 100 : target;
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    if (rec.method == "POST" && rec.path.rfind("/mute?value=", 0) == 0) {
      mute_ = parse_jsonish_int(rec.path, 12) != 0 ? 1 : 0;
      reply(fd, 200, "{\"ok\":true}");
      return;
    }
    reply(fd, 404, "{\"error\":\"not found\"}");
  }

  void loop() {
    while (!stop_.load()) {
      pollfd pfd{};
      pfd.fd = listen_fd_;
      pfd.events = POLLIN;
      const int pr = poll(&pfd, 1, 50);
      if (pr <= 0) continue;
      const int client = accept(listen_fd_, nullptr, nullptr);
      if (client < 0) continue;
      handle(client);
      close(client);
    }
  }
};

int64_t test_now() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
      .count();
}

std::unique_ptr<HttpProfileOutput> make_output(const char *json, int port,
                                               int step) {
  OutputProfile profile;
  std::string error;
  assert(parse_output_profile_json(json, profile, error));
  auto out = std::make_unique<HttpProfileOutput>(
      profile, std::make_unique<PosixHttpTransport>());
  OutputConfig cfg;
  cfg.id = out->id();
  cfg.ip = "127.0.0.1";
  cfg.scheme = ""; /* profile base.scheme default is http */
  cfg.port = port;
  cfg.step = step;
  assert(out->configure(cfg));
  assert(out->config().scheme == "http");
  assert(out->open());
  return out;
}

const char kGenericProfile[] = R"JSON({
  "schema": 1,
  "id": "test-amp",
  "name": "Test Amp",
  "base": {"scheme": "http"},
  "volume": {"min": 0, "max": 100, "unmute_on_volume": true},
  "status": {
    "method": "GET",
    "path": "/api/status",
    "headers": {"X-Test": "status"},
    "volume": {"type": "json", "path": "volume"},
    "mute": {"type": "json", "path": "muted"}
  },
  "commands": {
    "volume_up": [{"method": "POST", "path": "/api/volume",
      "headers": {"X-Test": "command"},
      "body": "{\"volume\":{target}}"}],
    "volume_down": [{"method": "POST", "path": "/api/volume",
      "headers": {"X-Test": "command"},
      "body": "{\"volume\":{target}}"}],
    "mute_on": [{"method": "POST", "path": "/api/mute",
      "body": "{\"muted\":true}"}],
    "mute_off": [{"method": "POST", "path": "/api/mute",
      "body": "{\"muted\":false}"}]
  }
})JSON";

const char kScaledProfile[] = R"JSON({
  "schema": 1,
  "id": "scaled-amp",
  "name": "Scaled Amp",
  "volume": {"min": 0, "max": 200, "unmute_on_volume": true},
  "status": {
    "method": "GET",
    "path": "/api/status",
    "volume": {"type": "json", "path": "data.level"},
    "mute": {"type": "json", "path": "data.muted"}
  },
  "commands": {
    "volume_up": [
      {"method": "POST", "path": "/api/unmute"},
      {"method": "POST", "path": "/api/level", "body": "{target}"}
    ],
    "volume_down": [
      {"method": "POST", "path": "/api/unmute"},
      {"method": "POST", "path": "/api/level", "body": "{target}"}
    ],
    "mute_on": [{"method": "POST", "path": "/api/mute", "body": "1"}],
    "mute_off": [{"method": "POST", "path": "/api/mute", "body": "0"}]
  }
})JSON";

const char kRegexProfile[] = R"JSON({
  "schema": 1,
  "id": "regex-amp",
  "name": "Regex Amp",
  "status": {
    "method": "GET",
    "path": "/status-text",
    "volume": {"type": "regex", "pattern": "volume=([0-9]+)"},
    "mute": {"type": "regex", "pattern": "mute=([01])"}
  },
  "commands": {
    "volume_up": [{"method": "POST", "path": "/volume?value={target}"}],
    "volume_down": [{"method": "POST", "path": "/volume?value={target}"}],
    "mute_on": [{"method": "POST", "path": "/mute?value=1"}],
    "mute_off": [{"method": "POST", "path": "/mute?value=0"}]
  }
})JSON";

} // namespace

int main() {
  MockAmpServer server;
  server.set_state(25, 0);
  {
    auto out = make_output(kGenericProfile, server.port(), 2);
    assert(out->id() == "custom:test-amp");
    assert(out->capabilities().supports_mute);
    assert(out->sync());
    auto st = out->state();
    assert(st.synced && st.volume == 25 && st.mute == 0);

    auto reqs = server.requests();
    assert(reqs.size() == 1);
    assert(reqs[0].headers["x-test"] == "status");

    out->volume_up(test_now());
    st = out->state();
    assert(st.volume == 27 && server.volume() == 27);
    reqs = server.requests();
    assert(reqs.back().path == "/api/volume");
    assert(reqs.back().body == "{\"volume\":27}");
    assert(reqs.back().headers["x-test"] == "command");

    out->volume_down(test_now());
    assert(out->state().volume == 25 && server.volume() == 25);

    out->toggle_mute(test_now());
    assert(out->state().mute == 1 && server.mute() == 1);
    out->toggle_mute(test_now());
    assert(out->state().mute == 0 && server.mute() == 0);

    out->toggle_mute(test_now());
    assert(out->state().mute == 1 && server.mute() == 1);
    out->volume_up(test_now());
    reqs = server.requests();
    assert(reqs.size() >= 2);
    assert(reqs[reqs.size() - 2].path == "/api/mute");
    assert(reqs[reqs.size() - 2].body == "{\"muted\":false}");
    assert(reqs.back().path == "/api/volume");
    assert(out->state().mute == 0 && out->state().volume == 27);
    assert(server.mute() == 0 && server.volume() == 27);

    server.set_state(99, 0);
    assert(out->sync());
    assert(out->state().volume == 99);
    out->volume_up(test_now());
    assert(out->state().volume == 100 && server.volume() == 100);

    server.set_state(100, 1);
    assert(out->sync());
    out->volume_up(test_now());
    assert(out->state().volume == 100 && out->state().mute == 0);
    assert(server.volume() == 100 && server.mute() == 0);

    server.set_fail_status(true);
    assert(!out->sync());
    st = out->state();
    assert(!st.synced && st.last_error == "HTTP 500");
    server.set_fail_status(false);
    assert(out->sync());
    assert(out->state().synced);
  }

  server.set_state(100, 0);
  {
    auto out = make_output(kScaledProfile, server.port(), 5);
    assert(out->sync());
    auto st = out->state();
    assert(st.volume == 50 && st.mute == 0);
    out->volume_up(test_now());
    st = out->state();
    assert(st.volume == 55);
    const auto reqs = server.requests();
    assert(reqs[reqs.size() - 2].path == "/api/unmute");
    assert(reqs.back().path == "/api/level");
    assert(reqs.back().body == "110");
    assert(server.volume() == 110);
    out->volume_down(test_now());
    assert(out->state().volume == 50 && server.volume() == 100);
  }

  server.set_state(40, 1);
  {
    auto out = make_output(kRegexProfile, server.port(), 1);
    assert(out->sync());
    auto st = out->state();
    assert(st.volume == 40 && st.mute == 1);
    out->volume_up(test_now());
    st = out->state();
    assert(st.volume == 41 && st.mute == 0);
    assert(server.volume() == 41 && server.mute() == 0);
  }

  std::printf("custom profile http tests passed\n");
  return 0;
}
