// SPDX-License-Identifier: GPL-3.0-or-later
/* Raw TLS socket wrapper for WebSocket secure connections (PS5 SceSsl). */
#pragma once

#include <cstddef>
#include <string>

namespace ps5vol::host {

class TlsSocket {
public:
  TlsSocket() = default;
  ~TlsSocket() { close(); }
  TlsSocket(const TlsSocket &) = delete;
  TlsSocket &operator=(const TlsSocket &) = delete;

  bool connect(const std::string &ip, int port, const std::string &hostname,
               int timeout_ms, std::string &error);
  void close();
  bool is_open() const { return ssl_id_ >= 0; }
  bool write_all(const void *data, size_t len, int timeout_ms,
                 std::string &error);
  bool read_exact(void *out, size_t len, int timeout_ms, std::string &error);
  bool read_some(void *out, size_t cap, int timeout_ms, size_t &got,
                 std::string &error, bool *eof = nullptr);

private:
  int fd_ = -1;
  int ssl_id_ = -1;
};

} // namespace ps5vol::host
