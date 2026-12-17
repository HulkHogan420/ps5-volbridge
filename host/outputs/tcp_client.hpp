// SPDX-License-Identifier: GPL-3.0-or-later
/* Small bounded POSIX TCP client shared by built-in network adapters. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ps5vol::host {

class TcpSocket {
public:
  TcpSocket() = default;
  ~TcpSocket() { close(); }
  TcpSocket(const TcpSocket &) = delete;
  TcpSocket &operator=(const TcpSocket &) = delete;

  bool connect(const std::string &ip, int port, int timeout_ms,
               std::string &error);
  void close();
  bool is_open() const { return fd_ >= 0; }
  int fd() const { return fd_; }
  int release_fd() {
    const int fd = fd_;
    fd_ = -1;
    pending_.clear();
    return fd;
  }
  void adopt_fd(int fd) {
    close();
    fd_ = fd;
  }

  bool write_all(const void *data, size_t len, int timeout_ms,
                 std::string &error);
  bool write_text(const std::string &text, int timeout_ms, std::string &error);
  bool read_line(std::string &line, int timeout_ms, std::string &error,
                 bool *eof = nullptr);
  bool read_exact(void *out, size_t len, int timeout_ms, std::string &error);
  bool read_some(void *out, size_t cap, int timeout_ms, size_t &got,
                 std::string &error, bool *eof = nullptr);

private:
  bool wait_short(short events, int timeout_ms, std::string &error);
  bool fill_pending(int timeout_ms, std::string &error, bool *eof);

  int fd_ = -1;
  std::string pending_;
};

} // namespace ps5vol::host
