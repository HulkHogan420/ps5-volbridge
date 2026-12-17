// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/posix_http_transport.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

int64_t mono_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool parse_http_url(const std::string &url, std::string &host, int &port,
                    std::string &path) {
  static const char kPrefix[] = "http://";
  if (url.compare(0, sizeof(kPrefix) - 1, kPrefix) != 0) return false;
  const std::string rest = url.substr(sizeof(kPrefix) - 1);
  const size_t slash = rest.find('/');
  const std::string authority =
      slash == std::string::npos ? rest : rest.substr(0, slash);
  path = slash == std::string::npos ? "/" : rest.substr(slash);
  const size_t colon = authority.rfind(':');
  port = 80;
  host = authority;
  if (colon != std::string::npos) {
    host = authority.substr(0, colon);
    const std::string port_text = authority.substr(colon + 1);
    if (port_text.empty() || port_text.size() > 5) return false;
    int p = 0;
    for (char c : port_text) {
      if (c < '0' || c > '9') return false;
      p = p * 10 + (c - '0');
    }
    if (p < 1 || p > 65535) return false;
    port = p;
  }
  in_addr addr{};
  return inet_pton(AF_INET, host.c_str(), &addr) == 1;
}

int wait_socket(int fd, short events, int64_t deadline) {
  for (;;) {
    const int64_t left = deadline - mono_ms();
    if (left <= 0) return 0;
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = events;
    const int rc = poll(&pfd, 1, left > 1000 ? 1000 : static_cast<int>(left));
    if (rc < 0 && errno == EINTR) continue;
    if (rc < 0) return 0;
    if (rc == 0) continue;
    return pfd.revents;
  }
}

bool send_all(int fd, const std::string &data, int64_t deadline) {
  size_t sent = 0;
  while (sent < data.size()) {
    const ssize_t n =
        send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
    if (n > 0) {
      sent += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      if (!(wait_socket(fd, POLLOUT, deadline) & POLLOUT)) return false;
      continue;
    }
    return false;
  }
  return true;
}

} // namespace

bool PosixHttpTransport::request(const HttpRequest &request,
                                 HttpResponse &response) {
  response = HttpResponse{};
  std::string host, path;
  int port = 80;
  if (!parse_http_url(request.url, host, port, path)) {
    response.error = "host test transport supports only http:// IPv4 URLs";
    return false;
  }
  const int timeout_ms = request.timeout_ms > 0 ? request.timeout_ms : 2000;
  const int64_t deadline = mono_ms() + timeout_ms;
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    response.error = "socket failed";
    return false;
  }
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, host.c_str(), &addr.sin_addr);
  int rc = connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  if (rc < 0 && errno == EINPROGRESS) {
    if (!(wait_socket(fd, POLLOUT, deadline) & POLLOUT)) {
      close(fd);
      response.error = "connect timeout";
      return false;
    }
    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
      close(fd);
      response.error = "connect failed";
      return false;
    }
  } else if (rc < 0) {
    close(fd);
    response.error = "connect failed";
    return false;
  }

  std::string raw = request.method + " " + path + " HTTP/1.0\r\n";
  raw += "Host: " + host;
  if (port != 80) raw += ":" + std::to_string(port);
  raw += "\r\nConnection: close\r\n";
  for (const auto &header : request.headers)
    raw += header.first + ": " + header.second + "\r\n";
  if (!request.body.empty() || request.method == "POST" ||
      request.method == "PUT")
    raw += "Content-Length: " + std::to_string(request.body.size()) + "\r\n";
  raw += "\r\n";
  raw += request.body;
  if (!send_all(fd, raw, deadline)) {
    close(fd);
    response.error = "send failed";
    return false;
  }

  std::string received;
  char buf[2048];
  for (;;) {
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n > 0) {
      if (received.size() + static_cast<size_t>(n) >
          kHttpTransportMaxResponseBytes + 4096) {
        close(fd);
        response.error = "response too large";
        return false;
      }
      received.append(buf, static_cast<size_t>(n));
      continue;
    }
    if (n == 0) break;
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      const int revents = wait_socket(fd, POLLIN, deadline);
      if (revents == 0) {
        close(fd);
        response.error = "response timeout";
        return false;
      }
      if (revents & POLLIN) continue;
      if (revents & POLLHUP) continue;
      close(fd);
      response.error = "receive failed";
      return false;
    }
    close(fd);
    response.error = "receive failed";
    return false;
  }
  close(fd);

  const size_t header_end = received.find("\r\n\r\n");
  if (header_end == std::string::npos) {
    response.error = "incomplete HTTP response";
    return false;
  }
  const size_t first_eol = received.find('\n');
  const std::string status_line = received.substr(0, first_eol);
  int status = 0;
  if (sscanf(status_line.c_str(), "HTTP/%*s %d", &status) != 1) {
    response.error = "invalid HTTP status";
    return false;
  }
  response.status = status;
  response.body = received.substr(header_end + 4);
  if (response.body.size() > kHttpTransportMaxResponseBytes)
    response.body.resize(kHttpTransportMaxResponseBytes);
  return true;
}

} // namespace ps5vol::host
