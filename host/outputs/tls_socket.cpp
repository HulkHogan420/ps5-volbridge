// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/tls_socket.hpp"

#include "outputs/tcp_client.hpp"

#ifndef PS5VOL_HOST_TESTS
#include "ps5_net.hpp"
#endif

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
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

namespace {

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

} // namespace

#ifndef PS5VOL_HOST_TESTS
namespace {

int clamp_timeout_ms(int timeout_ms) {
  if (timeout_ms <= 0) return 2000;
  if (timeout_ms > 30000) return 30000;
  return timeout_ms;
}

bool set_blocking_with_timeout(int fd, int timeout_ms, std::string &error) {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0 && fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) < 0) {
    error = "TLS socket setup failed";
    return false;
  }
  timeval tv{};
  const int ms = clamp_timeout_ms(timeout_ms);
  tv.tv_sec = ms / 1000;
  tv.tv_usec = (ms % 1000) * 1000;
  if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0 ||
      setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) {
    error = "TLS socket setup failed";
    return false;
  }
  return true;
}

bool set_socket_timeout(int fd, int timeout_ms) {
  if (fd < 0) return false;
  timeval tv{};
  const int ms = clamp_timeout_ms(timeout_ms);
  tv.tv_sec = ms / 1000;
  tv.tv_usec = (ms % 1000) * 1000;
  return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
         setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
}

} // namespace
#endif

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
  if (!set_blocking_with_timeout(fd, timeout_ms, error)) {
    ::close(fd);
    return false;
  }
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
#ifndef PS5VOL_HOST_TESTS
  if (ssl_id_ < 0) {
    error = "TLS not connected";
    return false;
  }
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  const char *p = static_cast<const char *>(data);
  size_t sent = 0;
  while (sent < len) {
    const int64_t left = deadline - monotonic_ms();
    if (left <= 0) {
      error = "TLS write timeout";
      return false;
    }
    (void)set_socket_timeout(fd_, static_cast<int>(left));
    errno = 0;
    const int rc =
        sceSslWrite(ssl_id_, const_cast<char *>(p + sent), len - sent, 0);
    if (rc <= 0) {
      if (rc < 0 && errno == EINTR) continue;
      error = (errno == EAGAIN || errno == EWOULDBLOCK) ? "TLS write timeout"
                                                        : "TLS write failed";
      return false;
    }
    sent += static_cast<size_t>(rc);
  }
  return true;
#else
  (void)data;
  (void)len;
  (void)timeout_ms;
  error = "TLS websocket is only available on PS5";
  return false;
#endif
}

bool TlsSocket::read_exact(void *out, size_t len, int timeout_ms,
                           std::string &error) {
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  size_t got = 0;
  while (got < len) {
    const int64_t left = deadline - monotonic_ms();
    if (left <= 0) {
      error = "timeout";
      return false;
    }
    size_t chunk = 0;
    bool eof = false;
    if (!read_some(static_cast<char *>(out) + got, len - got,
                   static_cast<int>(left), chunk, error, &eof))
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
  if (ssl_id_ < 0) {
    error = "TLS not connected";
    return false;
  }
  if (cap == 0) return true;
  const int request_timeout = timeout_ms > 0 ? timeout_ms : 2000;
  (void)set_socket_timeout(fd_, request_timeout);
  const int64_t deadline = monotonic_ms() + request_timeout;
  for (;;) {
    const int64_t left = deadline - monotonic_ms();
    if (left <= 0) {
      error = "timeout";
      return false;
    }
    (void)set_socket_timeout(fd_, static_cast<int>(left));
    errno = 0;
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
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      error = "timeout";
      return false;
    }
    error = "TLS read failed";
    return false;
  }
#else
  (void)out;
  (void)cap;
  (void)timeout_ms;
  error = "TLS websocket is only available on PS5";
  return false;
#endif
}

} // namespace ps5vol::host
