// SPDX-License-Identifier: GPL-3.0-or-later
/* Minimal RFC6455 text WebSocket client (ws:// and PS5 wss://). */
#pragma once

#include "outputs/tcp_client.hpp"
#include "outputs/tls_socket.hpp"

#include <string>

namespace ps5vol::host {

class WebSocketClient {
public:
  WebSocketClient() = default;
  ~WebSocketClient() { close(); }
  WebSocketClient(const WebSocketClient &) = delete;
  WebSocketClient &operator=(const WebSocketClient &) = delete;

  bool connect(const std::string &ip, int port, bool secure,
               const std::string &path, int timeout_ms, std::string &error);
  void close();
  bool is_open() const { return secure_ ? tls_.is_open() : tcp_.is_open(); }

  bool send_text(const std::string &text, int timeout_ms, std::string &error);
  bool recv_text(std::string &text, int timeout_ms, std::string &error);

private:
  bool write_all(const void *data, size_t len, int timeout_ms,
                 std::string &error);
  bool read_exact(void *out, size_t len, int timeout_ms, std::string &error);
  bool read_some(void *out, size_t cap, int timeout_ms, size_t &got,
                 std::string &error, bool *eof = nullptr);
  bool send_frame(unsigned char opcode, const std::string &payload,
                  int timeout_ms, std::string &error);

  bool secure_ = false;
  TcpSocket tcp_;
  TlsSocket tls_;
  std::string pending_read_;
};

} // namespace ps5vol::host
