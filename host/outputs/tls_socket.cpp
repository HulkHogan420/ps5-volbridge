// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/tls_socket.hpp"

#include "outputs/tcp_client.hpp"

#ifndef PS5VOL_HOST_TESTS
#include "ps5_net.hpp"
#endif

#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <string>

#ifndef PS5VOL_HOST_TESTS
extern "C" {
int sceSslCreateConnection(int, int, const char *);
int sceSslConnect(int);
int sceSslDeleteConnection(int);
int sceSslDisableVerifyOption(int, unsigned int);
int sceSslWrite(int, void *, size_t, int);
int sceSslRead(int, void *, size_t, int);
}
#endif

namespace ps5vol::host {

bool TlsSocket::connect(const std::string &ip, int port,
                        const std::string &hostname, int timeout_ms,
                        std::string &error) {
  close();
#ifndef PS5VOL_HOST_TESTS
  TcpSocket tcp;
  if (!tcp.connect(ip, port, timeout_ms, error)) return false;
  int net_mem = -1, ssl_ctx = -1;
  Ps5NetInitError net_err;
  if (!ps5_net_ensure(net_mem, ssl_ctx, &net_err)) {
    error = "network init failed";
    return false;
  }
  const int fd = tcp.release_fd();
  const int ssl_id = sceSslCreateConnection(ssl_ctx, fd, hostname.c_str());
  if (ssl_id < 0) {
    ::close(fd);
    error = "TLS connection create failed";
    return false;
  }
  (void)sceSslDisableVerifyOption(ssl_id, 0x3f);
  const int rc = sceSslConnect(ssl_id);
  if (rc < 0) {
    sceSslDeleteConnection(ssl_id);
    ::close(fd);
    error = "TLS connect failed";
    return false;
  }
  fd_ = fd;
  ssl_id_ = ssl_id;
  return true;
#else
  (void)ip;
  (void)port;
  (void)hostname;
  (void)timeout_ms;
  error = "TLS websocket is only available on PS5";
  return false;
#endif
}

void TlsSocket::close() {
#ifndef PS5VOL_HOST_TESTS
  if (ssl_id_ >= 0) {
    sceSslDeleteConnection(ssl_id_);
    ssl_id_ = -1;
  }
#endif
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

bool TlsSocket::write_all(const void *data, size_t len, int timeout_ms,
                          std::string &error) {
  (void)timeout_ms;
#ifndef PS5VOL_HOST_TESTS
  if (ssl_id_ < 0) {
    error = "TLS not connected";
    return false;
  }
  const char *p = static_cast<const char *>(data);
  size_t sent = 0;
  while (sent < len) {
    const int rc =
        sceSslWrite(ssl_id_, const_cast<char *>(p + sent), len - sent, 0);
    if (rc <= 0) {
      error = "TLS write failed";
      return false;
    }
    sent += static_cast<size_t>(rc);
  }
  return true;
#else
  (void)data;
  (void)len;
  error = "TLS websocket is only available on PS5";
  return false;
#endif
}

bool TlsSocket::read_exact(void *out, size_t len, int timeout_ms,
                           std::string &error) {
  size_t got = 0;
  while (got < len) {
    size_t chunk = 0;
    bool eof = false;
    if (!read_some(static_cast<char *>(out) + got, len - got, timeout_ms, chunk,
                   error, &eof))
      return false;
    if (chunk == 0) {
      error = eof ? "connection closed" : "timeout";
      return false;
    }
    got += chunk;
  }
  return true;
}

bool TlsSocket::read_some(void *out, size_t cap, int timeout_ms, size_t &got,
                          std::string &error, bool *eof) {
  got = 0;
  if (eof) *eof = false;
#ifndef PS5VOL_HOST_TESTS
  (void)timeout_ms;
  if (ssl_id_ < 0) {
    error = "TLS not connected";
    return false;
  }
  const int rc = sceSslRead(ssl_id_, out, cap, 0);
  if (rc > 0) {
    got = static_cast<size_t>(rc);
    return true;
  }
  if (rc == 0) {
    if (eof) *eof = true;
    error = "connection closed";
    return false;
  }
  error = "TLS read failed";
  return false;
#else
  (void)out;
  (void)cap;
  (void)timeout_ms;
  error = "TLS websocket is only available on PS5";
  return false;
#endif
}

} // namespace ps5vol::host
