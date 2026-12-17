// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/websocket_client.hpp"

#include "encoding_util.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

void fill_random(unsigned char *out, size_t len) {
  const int fd = open("/dev/urandom", O_RDONLY);
  size_t got = 0;
  if (fd >= 0) {
    while (got < len) {
      const ssize_t n = read(fd, out + got, len - got);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;
      got += static_cast<size_t>(n);
    }
    close(fd);
  }
  while (got < len)
    out[got++] = static_cast<unsigned char>(rand() & 0xff);
}

} // namespace

bool WebSocketClient::write_all(const void *data, size_t len, int timeout_ms,
                                std::string &error) {
  return secure_ ? tls_.write_all(data, len, timeout_ms, error)
                 : tcp_.write_all(data, len, timeout_ms, error);
}

bool WebSocketClient::read_exact(void *out, size_t len, int timeout_ms,
                                 std::string &error) {
  return secure_ ? tls_.read_exact(out, len, timeout_ms, error)
                 : tcp_.read_exact(out, len, timeout_ms, error);
}

bool WebSocketClient::read_some(void *out, size_t cap, int timeout_ms,
                                size_t &got, std::string &error, bool *eof) {
  return secure_ ? tls_.read_some(out, cap, timeout_ms, got, error, eof)
                 : tcp_.read_some(out, cap, timeout_ms, got, error, eof);
}

bool WebSocketClient::connect(const std::string &ip, int port, bool secure,
                              const std::string &path, int timeout_ms,
                              std::string &error) {
  close();
  secure_ = secure;
  if (secure_) {
    if (!tls_.connect(ip, port, ip, timeout_ms, error)) return false;
  } else {
    if (!tcp_.connect(ip, port, timeout_ms, error)) return false;
  }
  unsigned char key_bytes[16];
  fill_random(key_bytes, sizeof(key_bytes));
  const std::string key = ps5vol::base64_encode(
      std::string(reinterpret_cast<char *>(key_bytes), sizeof(key_bytes)));
  const std::string path_part = path.empty() ? "/" : path;
  const std::string host = ip + ":" + std::to_string(port);
  const std::string req =
      "GET " + path_part + " HTTP/1.1\r\nHost: " + host +
      "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " +
      key + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
  if (!write_all(req.data(), req.size(), timeout_ms, error)) {
    close();
    return false;
  }
  std::string headers;
  while (headers.find("\r\n\r\n") == std::string::npos) {
    char c = 0;
    if (!read_exact(&c, 1, timeout_ms, error)) {
      close();
      return false;
    }
    headers.push_back(c);
    if (headers.size() > 8192) {
      close();
      error = "websocket handshake too large";
      return false;
    }
  }
  const size_t line_end = headers.find("\r\n");
  const std::string status = headers.substr(0, line_end);
  if (status.find("101") == std::string::npos) {
    close();
    error = "websocket upgrade refused: " + status;
    return false;
  }
  return true;
}

void WebSocketClient::close() {
  tcp_.close();
  tls_.close();
}

bool WebSocketClient::send_frame(unsigned char opcode,
                                 const std::string &payload, int timeout_ms,
                                 std::string &error) {
  std::string frame;
  frame.push_back(static_cast<char>(0x80 | opcode));
  const size_t len = payload.size();
  if (len <= 125) {
    frame.push_back(static_cast<char>(0x80 | len));
  } else if (len <= 65535) {
    frame.push_back(static_cast<char>(0x80 | 126));
    frame.push_back(static_cast<char>((len >> 8) & 0xff));
    frame.push_back(static_cast<char>(len & 0xff));
  } else {
    frame.push_back(static_cast<char>(0x80 | 127));
    for (int i = 7; i >= 0; --i)
      frame.push_back(
          static_cast<char>((static_cast<uint64_t>(len) >> (i * 8)) & 0xff));
  }
  unsigned char mask[4];
  fill_random(mask, sizeof(mask));
  frame.append(reinterpret_cast<char *>(mask), sizeof(mask));
  for (size_t i = 0; i < len; ++i)
    frame.push_back(static_cast<char>(static_cast<unsigned char>(payload[i]) ^
                                      mask[i % 4]));
  return write_all(frame.data(), frame.size(), timeout_ms, error);
}

bool WebSocketClient::send_text(const std::string &text, int timeout_ms,
                                std::string &error) {
  if (!is_open()) {
    error = "websocket not connected";
    return false;
  }
  return send_frame(0x1, text, timeout_ms, error);
}

bool WebSocketClient::recv_text(std::string &text, int timeout_ms,
                                std::string &error) {
  text.clear();
  for (int attempt = 0; attempt < 20; ++attempt) {
    unsigned char head[2] = {};
    if (!read_exact(head, 2, timeout_ms, error)) return false;
    const unsigned char opcode = head[0] & 0x0f;
    const bool masked = (head[1] & 0x80) != 0;
    uint64_t len = head[1] & 0x7f;
    if (len == 126) {
      unsigned char ext[2] = {};
      if (!read_exact(ext, 2, timeout_ms, error)) return false;
      len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
    } else if (len == 127) {
      unsigned char ext[8] = {};
      if (!read_exact(ext, 8, timeout_ms, error)) return false;
      len = 0;
      for (int i = 0; i < 8; ++i)
        len = (len << 8) | ext[i];
    }
    if (len > 65536) {
      error = "websocket frame too large";
      return false;
    }
    unsigned char mask[4] = {};
    if (masked && !read_exact(mask, 4, timeout_ms, error)) return false;
    std::string payload(static_cast<size_t>(len), '\0');
    if (len > 0 && !read_exact(&payload[0], payload.size(), timeout_ms, error))
      return false;
    if (masked) {
      for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^
                                       mask[i % 4]);
    }
    if (opcode == 0x9) { /* ping */
      std::string ignored;
      (void)send_frame(0xa, payload, timeout_ms, ignored);
      continue;
    }
    if (opcode == 0xa) continue; /* pong */
    if (opcode == 0x8) {
      error = "websocket closed by peer";
      close();
      return false;
    }
    if (opcode == 0x1) {
      text = std::move(payload);
      return true;
    }
  }
  error = "websocket frame limit";
  return false;
}

} // namespace ps5vol::host
