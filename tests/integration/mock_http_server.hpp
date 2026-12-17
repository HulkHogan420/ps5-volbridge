// SPDX-License-Identifier: GPL-3.0-or-later
/* Tiny loopback HTTP test server used by adapter integration tests. */
#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace testutil {

struct MockRequest {
  std::string method;
  std::string path;
  std::string body;
  std::map<std::string, std::string> headers;
};

struct MockResponse {
  int status = 200;
  std::string body;
  std::string content_type = "application/json";
};

class MockHttpServer {
public:
  using Handler = std::function<MockResponse(const MockRequest &)>;

  explicit MockHttpServer(Handler handler) : handler_(std::move(handler)) {
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    assert(listen_fd_ >= 0);
    int one = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    assert(bind(listen_fd_, reinterpret_cast<sockaddr *>(&addr),
                sizeof(addr)) == 0);
    assert(listen(listen_fd_, 16) == 0);
    socklen_t len = sizeof(addr);
    assert(getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&addr), &len) ==
           0);
    port_ = ntohs(addr.sin_port);
    thread_ = std::thread([this]() { loop(); });
  }

  ~MockHttpServer() {
    stop_.store(true);
    thread_.join();
    close(listen_fd_);
  }

  int port() const { return port_; }

  void set_handler(Handler handler) {
    std::lock_guard<std::mutex> lock(mu_);
    handler_ = std::move(handler);
  }

  void record(MockRequest req) {
    std::lock_guard<std::mutex> lock(mu_);
    requests_.push_back(std::move(req));
  }

  std::vector<MockRequest> requests() {
    std::lock_guard<std::mutex> lock(mu_);
    return requests_;
  }

private:
  int listen_fd_ = -1;
  int port_ = 0;
  Handler handler_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mu_;
  std::vector<MockRequest> requests_;

  static void send_all(int fd, const std::string &data) {
    size_t sent = 0;
    while (sent < data.size()) {
      const ssize_t n =
          send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
      if (n <= 0) break;
      sent += static_cast<size_t>(n);
    }
  }

  static std::string lower(std::string s) {
    for (char &c : s)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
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
    char buf[2048];
    while (raw.find("\r\n\r\n") == std::string::npos) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) return;
      raw.append(buf, static_cast<size_t>(n));
      if (raw.size() > 65536) return;
    }
    const size_t header_end = raw.find("\r\n\r\n");
    const std::string head = raw.substr(0, header_end);
    const size_t first_eol = head.find("\r\n");
    const std::string first = head.substr(0, first_eol);
    MockRequest req;
    char method[16] = {}, path[1024] = {};
    assert(sscanf(first.c_str(), "%15s %1023s", method, path) == 2);
    req.method = method;
    req.path = path;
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
        req.headers[name] = value;
        if (name == "content-length")
          content_length =
              static_cast<size_t>(std::strtoul(value.c_str(), nullptr, 10));
      }
      if (eol == std::string::npos) break;
      pos = eol + 2;
    }
    req.body = raw.substr(header_end + 4);
    while (req.body.size() < content_length) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      req.body.append(buf, static_cast<size_t>(n));
    }
    if (req.body.size() > content_length) req.body.resize(content_length);
    record(req);
    MockResponse resp;
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (handler_) resp = handler_(req);
    }
    const char *reason = resp.status == 200   ? "OK"
                         : resp.status == 404 ? "Not Found"
                         : resp.status == 500 ? "Internal Server Error"
                                              : "Error";
    const std::string out =
        "HTTP/1.0 " + std::to_string(resp.status) + " " + reason +
        "\r\nContent-Type: " + resp.content_type +
        "\r\nContent-Length: " + std::to_string(resp.body.size()) +
        "\r\nConnection: close\r\n\r\n" + resp.body;
    send_all(fd, out);
  }
};

} // namespace testutil
