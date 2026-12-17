// SPDX-License-Identifier: GPL-3.0-or-later
/* Socket-level tests for the built-in MusicCast and Sonos HTTP adapters. */
#include "outputs/musiccast_output_backend.hpp"
#include "outputs/posix_http_transport.hpp"
#include "outputs/sonos_output_backend.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace ps5vol::host;

namespace {

int64_t mono_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

std::string lower(std::string s) {
  for (char &c : s)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}

class MockDeviceServer {
public:
  MockDeviceServer() {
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

  ~MockDeviceServer() {
    stop_.store(true);
    thread_.join();
    close(listen_fd_);
  }

  int port() const { return port_; }

  void set_fail(bool fail) {
    std::lock_guard<std::mutex> lock(mu_);
    fail_ = fail;
  }
  void set_mc(int dev, int mute) {
    std::lock_guard<std::mutex> lock(mu_);
    mc_volume_ = dev;
    mc_mute_ = mute;
  }
  int mc_volume() {
    std::lock_guard<std::mutex> lock(mu_);
    return mc_volume_;
  }
  int mc_mute() {
    std::lock_guard<std::mutex> lock(mu_);
    return mc_mute_;
  }
  void set_sonos(int volume, int mute) {
    std::lock_guard<std::mutex> lock(mu_);
    sonos_volume_ = volume;
    sonos_mute_ = mute;
  }
  int sonos_volume() {
    std::lock_guard<std::mutex> lock(mu_);
    return sonos_volume_;
  }
  int sonos_mute() {
    std::lock_guard<std::mutex> lock(mu_);
    return sonos_mute_;
  }
  std::string last_soap_action() {
    std::lock_guard<std::mutex> lock(mu_);
    return last_soap_action_;
  }

private:
  int listen_fd_ = -1;
  int port_ = 0;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mu_;
  bool fail_ = false;
  int mc_volume_ = 40;
  int mc_mute_ = 0;
  int sonos_volume_ = 40;
  int sonos_mute_ = 0;
  std::string last_soap_action_;

  static void send_all(int fd, const std::string &data) {
    size_t sent = 0;
    while (sent < data.size()) {
      const ssize_t n =
          send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
      if (n <= 0) break;
      sent += static_cast<size_t>(n);
    }
  }

  static void reply(int fd, int status, const std::string &body) {
    const char *reason = status == 200 ? "OK" : "Error";
    const std::string head =
        "HTTP/1.0 " + std::to_string(status) + " " + reason +
        "\r\nContent-Type: text/xml\r\n"
        "Content-Length: " +
        std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
    send_all(fd, head + body);
  }

  void loop() {
    while (!stop_.load()) {
      pollfd pfd{};
      pfd.fd = listen_fd_;
      pfd.events = POLLIN;
      const int rc = poll(&pfd, 1, 50);
      if (rc <= 0) continue;
      const int client = accept(listen_fd_, nullptr, nullptr);
      if (client < 0) continue;
      handle(client);
      close(client);
    }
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
    char method[16] = {}, path[512] = {};
    assert(sscanf(first.c_str(), "%15s %511s", method, path) == 2);
    std::map<std::string, std::string> headers;
    size_t content_length = 0;
    size_t pos = first_eol == std::string::npos ? head.size() : first_eol + 2;
    while (pos < head.size()) {
      const size_t eol = head.find("\r\n", pos);
      const std::string line = head.substr(
          pos, eol == std::string::npos ? head.size() - pos : eol - pos);
      const size_t colon = line.find(':');
      if (colon != std::string::npos) {
        const std::string name = lower(line.substr(0, colon));
        size_t a = colon + 1;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t'))
          ++a;
        const std::string value = line.substr(a);
        headers[name] = value;
        if (name == "content-length")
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
    body = body.substr(0, content_length);

    std::lock_guard<std::mutex> lock(mu_);
    if (fail_) {
      reply(fd, 500, "{\"error\":\"fail\"}");
      return;
    }
    const std::string req_path(path);
    if (strcmp(method, "GET") == 0 &&
        req_path == "/YamahaExtendedControl/v1/system/getFeatures") {
      reply(fd, 200,
            "{\"response_code\":0,\"zone\":[{\"id\":\"main\","
            "\"range_step\":[{\"id\":\"volume\",\"min\":0,\"max\":160,"
            "\"step\":1}]}]}");
      return;
    }
    if (strcmp(method, "GET") == 0 &&
        req_path == "/YamahaExtendedControl/v1/main/getStatus") {
      reply(fd, 200,
            "{\"response_code\":0,\"power\":\"on\",\"volume\":" +
                std::to_string(mc_volume_) +
                ",\"mute\":" + (mc_mute_ ? "true" : "false") + "}");
      return;
    }
    if (strcmp(method, "GET") == 0 &&
        req_path.rfind("/YamahaExtendedControl/v1/main/setVolume?volume=", 0) ==
            0) {
      const size_t eq = req_path.find('=');
      mc_volume_ = std::atoi(req_path.c_str() + eq + 1);
      reply(fd, 200, "{\"response_code\":0}");
      return;
    }
    if (strcmp(method, "GET") == 0 &&
        req_path.rfind("/YamahaExtendedControl/v1/main/setMute?enable=", 0) ==
            0) {
      mc_mute_ = req_path.find("enable=true") != std::string::npos ? 1 : 0;
      reply(fd, 200, "{\"response_code\":0}");
      return;
    }
    if (strcmp(method, "POST") == 0 &&
        req_path == "/MediaRenderer/RenderingControl/Control") {
      last_soap_action_ = headers["soapaction"];
      if (body.find("GetVolume") != std::string::npos) {
        reply(fd, 200,
              "<s:Envelope><s:Body><u:GetVolumeResponse><CurrentVolume>" +
                  std::to_string(sonos_volume_) +
                  "</CurrentVolume></u:GetVolumeResponse></s:Body>"
                  "</s:Envelope>");
        return;
      }
      if (body.find("SetVolume") != std::string::npos) {
        const size_t p = body.find("<DesiredVolume>");
        assert(p != std::string::npos);
        sonos_volume_ = std::atoi(body.c_str() + p + 15);
        reply(fd, 200, "<s:Envelope><s:Body></s:Body></s:Envelope>");
        return;
      }
      if (body.find("GetMute") != std::string::npos) {
        reply(fd, 200,
              "<s:Envelope><s:Body><u:GetMuteResponse><CurrentMute>" +
                  std::to_string(sonos_mute_) +
                  "</CurrentMute></u:GetMuteResponse></s:Body></s:Envelope>");
        return;
      }
      if (body.find("SetMute") != std::string::npos) {
        const size_t p = body.find("<DesiredMute>");
        assert(p != std::string::npos);
        sonos_mute_ = std::atoi(body.c_str() + p + 13);
        reply(fd, 200, "<s:Envelope><s:Body></s:Body></s:Envelope>");
        return;
      }
    }
    reply(fd, 404, "not found");
  }
};

void test_musiccast() {
  MockDeviceServer server;
  MusicCastOutputBackend mc(std::make_unique<PosixHttpTransport>());
  OutputConfig cfg;
  cfg.id = "musiccast";
  cfg.ip = "127.0.0.1";
  cfg.scheme.clear();
  cfg.port = server.port();
  cfg.step = 10;
  assert(mc.configure(cfg));
  assert(mc.open());
  if (!mc.sync()) {
    std::fprintf(stderr, "musiccast sync failed: %s\n",
                 mc.state().last_error.c_str());
    assert(false);
  }
  OutputState state = mc.state();
  assert(state.synced);
  assert(state.volume == 25); /* 40 of 160 */
  assert(state.mute == 0);

  const int64_t now = mono_ms();
  mc.volume_up(now);
  assert(server.mc_volume() == 56); /* 35% of 160 */
  state = mc.state();
  assert(state.volume == 35);
  mc.toggle_mute(now);
  assert(server.mc_mute() == 1);
  assert(mc.state().mute == 1);
  mc.volume_down(now);
  assert(server.mc_mute() == 0);
  assert(server.mc_volume() == 40);
  assert(mc.state().volume == 25);
  assert(mc.state().mute == 0);

  server.set_fail(true);
  assert(!mc.sync());
  state = mc.state();
  assert(!state.synced);
  assert(state.last_error.find("HTTP 500") != std::string::npos);
}

void test_sonos() {
  MockDeviceServer server;
  SonosOutputBackend sonos(std::make_unique<PosixHttpTransport>());
  OutputConfig cfg;
  cfg.id = "sonos";
  cfg.ip = "127.0.0.1";
  cfg.scheme.clear();
  cfg.port = server.port();
  cfg.step = 5;
  assert(sonos.configure(cfg));
  assert(sonos.open());
  assert(sonos.sync());
  OutputState state = sonos.state();
  assert(state.synced && state.volume == 40 && state.mute == 0);
  assert(server.last_soap_action().find("GetMute") != std::string::npos);

  const int64_t now = mono_ms();
  sonos.volume_up(now);
  assert(server.sonos_volume() == 45);
  assert(sonos.state().volume == 45);
  sonos.toggle_mute(now);
  assert(server.sonos_mute() == 1);
  assert(sonos.state().mute == 1);
  sonos.volume_down(now);
  assert(server.sonos_mute() == 0);
  assert(server.sonos_volume() == 40);
  assert(sonos.state().volume == 40);
  assert(sonos.state().mute == 0);
  assert(server.last_soap_action().find("SetVolume") != std::string::npos);

  server.set_fail(true);
  assert(!sonos.sync());
  state = sonos.state();
  assert(!state.synced);
  assert(state.last_error.find("HTTP 500") != std::string::npos);
}

} // namespace

int main() {
  test_musiccast();
  test_sonos();
  printf("builtin output http tests passed\n");
  return 0;
}
