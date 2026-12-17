// SPDX-License-Identifier: GPL-3.0-or-later
/* Tiny loopback TCP test server used by TCP/WebSocket adapter tests. */
#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace testutil {

class MockTcpServer {
public:
  using Handler = std::function<void(int client_fd)>;

  explicit MockTcpServer(Handler handler) : handler_(std::move(handler)) {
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
    assert(listen(listen_fd_, 8) == 0);
    socklen_t len = sizeof(addr);
    assert(getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&addr), &len) ==
           0);
    port_ = ntohs(addr.sin_port);
    thread_ = std::thread([this]() { loop(); });
  }

  ~MockTcpServer() {
    stop_.store(true);
    thread_.join();
    close(listen_fd_);
  }

  int port() const { return port_; }

private:
  int listen_fd_ = -1;
  int port_ = 0;
  Handler handler_;
  std::thread thread_;
  std::atomic<bool> stop_{false};

  void loop() {
    while (!stop_.load()) {
      pollfd pfd{};
      pfd.fd = listen_fd_;
      pfd.events = POLLIN;
      const int rc = poll(&pfd, 1, 50);
      if (rc <= 0) continue;
      const int client = accept(listen_fd_, nullptr, nullptr);
      if (client < 0) continue;
      if (handler_) handler_(client);
      close(client);
    }
  }
};

} // namespace testutil
