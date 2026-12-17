// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/tcp_client.hpp"

#ifndef PS5VOL_HOST_TESTS
#include "ps5_net.hpp"
#endif

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

int remaining_ms(int64_t deadline) {
  const int64_t left = deadline - monotonic_ms();
  return left > 0 ? static_cast<int>(left) : 0;
}

bool wait_fd(int fd, short events, int64_t deadline, std::string &error) {
  for (;;) {
    const int left = remaining_ms(deadline);
    if (left <= 0) {
      error = "timeout";
      return false;
    }
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = events;
    const int rc = poll(&pfd, 1, left);
    if (rc < 0) {
      if (errno == EINTR) continue;
      error = "poll failed";
      return false;
    }
    if (rc == 0) {
      error = "timeout";
      return false;
    }
    if (pfd.revents & (POLLERR | POLLNVAL)) {
      error = "socket error";
      return false;
    }
    if (pfd.revents & events) return true;
    if (pfd.revents & POLLHUP) {
      error = "connection closed";
      return false;
    }
  }
}

} // namespace

bool TcpSocket::connect(const std::string &ip, int port, int timeout_ms,
                        std::string &error) {
  close();
  error.clear();
  if (ip.empty() || port <= 0 || port > 65535) {
    error = "invalid address";
    return false;
  }
#ifndef PS5VOL_HOST_TESTS
  int net_mem = -1, ssl_ctx = -1;
  Ps5NetInitError net_err;
  if (!ps5_net_ensure(net_mem, ssl_ctx, &net_err)) {
    error = "network init failed";
    return false;
  }
#endif
  in_addr addr{};
  if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) {
    error = "invalid IPv4 address";
    return false;
  }
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    error = "socket failed";
    return false;
  }
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  sockaddr_in peer{};
  peer.sin_family = AF_INET;
  peer.sin_port = htons(static_cast<uint16_t>(port));
  peer.sin_addr = addr;
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  int rc = ::connect(fd, reinterpret_cast<sockaddr *>(&peer), sizeof(peer));
  if (rc < 0 && errno == EINPROGRESS) {
    std::string wait_error;
    if (!wait_fd(fd, POLLOUT, deadline, wait_error)) {
      ::close(fd);
      error = wait_error == "timeout" ? "connect timeout" : "connect failed";
      return false;
    }
    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
      ::close(fd);
      error = "connect failed";
      return false;
    }
  } else if (rc < 0) {
    ::close(fd);
    error = "connect failed";
    return false;
  }
  fd_ = fd;
  pending_.clear();
  return true;
}

void TcpSocket::close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  pending_.clear();
}

bool TcpSocket::wait_short(short events, int timeout_ms, std::string &error) {
  if (fd_ < 0) {
    error = "not connected";
    return false;
  }
  return wait_fd(fd_, events,
                 monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000), error);
}

bool TcpSocket::write_all(const void *data, size_t len, int timeout_ms,
                          std::string &error) {
  if (fd_ < 0) {
    error = "not connected";
    return false;
  }
  const char *p = static_cast<const char *>(data);
  size_t sent = 0;
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  while (sent < len) {
    const ssize_t n = send(fd_, p + sent, len - sent, MSG_NOSIGNAL);
    if (n > 0) {
      sent += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      if (!wait_fd(fd_, POLLOUT, deadline, error)) return false;
      continue;
    }
    error = "send failed";
    return false;
  }
  return true;
}

bool TcpSocket::write_text(const std::string &text, int timeout_ms,
                           std::string &error) {
  return write_all(text.data(), text.size(), timeout_ms, error);
}

bool TcpSocket::fill_pending(int timeout_ms, std::string &error, bool *eof) {
  if (eof) *eof = false;
  char buf[512];
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  for (;;) {
    if (fd_ < 0) {
      error = "not connected";
      return false;
    }
    const ssize_t n = recv(fd_, buf, sizeof(buf), 0);
    if (n > 0) {
      pending_.append(buf, static_cast<size_t>(n));
      return true;
    }
    if (n == 0) {
      if (eof) *eof = true;
      error = "connection closed";
      return false;
    }
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      if (!wait_fd(fd_, POLLIN, deadline, error)) return false;
      continue;
    }
    error = "receive failed";
    return false;
  }
}

bool TcpSocket::read_line(std::string &line, int timeout_ms, std::string &error,
                          bool *eof) {
  line.clear();
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  for (;;) {
    const size_t nl = pending_.find('\n');
    if (nl != std::string::npos) {
      line = pending_.substr(0, nl);
      pending_.erase(0, nl + 1);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      return true;
    }
    if (pending_.size() > 65536) {
      error = "line too long";
      return false;
    }
    const int left = remaining_ms(deadline);
    if (left <= 0) {
      error = "timeout";
      return false;
    }
    bool got_eof = false;
    if (!fill_pending(left, error, &got_eof)) {
      if (eof) *eof = got_eof;
      return false;
    }
  }
}

bool TcpSocket::read_exact(void *out, size_t len, int timeout_ms,
                           std::string &error) {
  char *dst = static_cast<char *>(out);
  size_t got = 0;
  const int64_t deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  while (got < len) {
    if (!pending_.empty()) {
      const size_t take = std::min(len - got, pending_.size());
      std::memcpy(dst + got, pending_.data(), take);
      pending_.erase(0, take);
      got += take;
      continue;
    }
    const int left = remaining_ms(deadline);
    if (left <= 0) {
      error = "timeout";
      return false;
    }
    bool got_eof = false;
    if (!fill_pending(left, error, &got_eof)) return false;
  }
  return true;
}

bool TcpSocket::read_some(void *out, size_t cap, int timeout_ms, size_t &got,
                          std::string &error, bool *eof) {
  got = 0;
  if (eof) *eof = false;
  if (cap == 0) return true;
  if (!pending_.empty()) {
    const size_t take = std::min(cap, pending_.size());
    std::memcpy(out, pending_.data(), take);
    pending_.erase(0, take);
    got = take;
    return true;
  }
  bool got_eof = false;
  if (!fill_pending(timeout_ms, error, &got_eof)) {
    if (eof) *eof = got_eof;
    return false;
  }
  const size_t take = std::min(cap, pending_.size());
  std::memcpy(out, pending_.data(), take);
  pending_.erase(0, take);
  got = take;
  return true;
}

} // namespace ps5vol::host
