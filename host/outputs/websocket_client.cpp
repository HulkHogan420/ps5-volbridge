// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/websocket_client.hpp"

#include "encoding_util.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <time.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace ps5vol::host {

namespace {

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void fill_random(unsigned char *out, size_t len) {
  static std::mutex mu;
  static int urandom_fd = -1;
  size_t got = 0;
  {
    std::lock_guard<std::mutex> lock(mu);
    if (urandom_fd < 0) urandom_fd = open("/dev/urandom", O_RDONLY);
    while (got < len && urandom_fd >= 0) {
      const ssize_t n = read(urandom_fd, out + got, len - got);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) {
        close(urandom_fd);
        urandom_fd = -1;
        break;
      }
      got += static_cast<size_t>(n);
    }
  }
  while (got < len)
    out[got++] = static_cast<unsigned char>(rand() & 0xff);
}

std::string lower_ascii(std::string s) {
  for (char &c : s)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}

bool header_has_token(const std::string &headers, const char *name,
                      const char *token) {
  const size_t header_end = headers.find("\r\n\r\n");
  const std::string block = headers.substr(
      0, header_end == std::string::npos ? headers.size() : header_end);
  const std::string lname(name);
  size_t pos = 0;
  while (pos < block.size()) {
    const size_t eol = block.find("\r\n", pos);
    const size_t end = eol == std::string::npos ? block.size() : eol;
    const std::string line = block.substr(pos, end - pos);
    const size_t colon = line.find(':');
    if (colon != std::string::npos &&
        lower_ascii(line.substr(0, colon)) == lname) {
      const std::string value = lower_ascii(line.substr(colon + 1));
      size_t start = 0;
      while (start <= value.size()) {
        const size_t comma = value.find(',', start);
        const size_t stop = comma == std::string::npos ? value.size() : comma;
        std::string item = value.substr(start, stop - start);
        const size_t a = item.find_first_not_of(" \t");
        if (a != std::string::npos) item = item.substr(a);
        while (!item.empty() && (item.back() == ' ' || item.back() == '\t'))
          item.pop_back();
        if (item == token) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
      }
    }
    if (eol == std::string::npos) break;
    pos = eol + 2;
  }
  return false;
}

} // namespace

bool WebSocketClient::write_all(const void *data, size_t len, int timeout_ms,
                                std::string &error) {
  return secure_ ? tls_.write_all(data, len, timeout_ms, error)
                 : tcp_.write_all(data, len, timeout_ms, error);
}

bool WebSocketClient::read_exact(void *out, size_t len, int timeout_ms,
                                 std::string &error) {
  char *dst = static_cast<char *>(out);
  size_t done = 0;
  while (done < len && !pending_read_.empty()) {
    const size_t take = std::min(len - done, pending_read_.size());
    std::memcpy(dst + done, pending_read_.data(), take);
    pending_read_.erase(0, take);
    done += take;
  }
  if (done == len) return true;
  return secure_ ? tls_.read_exact(dst + done, len - done, timeout_ms, error)
                 : tcp_.read_exact(dst + done, len - done, timeout_ms, error);
}

bool WebSocketClient::read_some(void *out, size_t cap, int timeout_ms,
                                size_t &got, std::string &error, bool *eof) {
  got = 0;
  if (eof) *eof = false;
  if (!pending_read_.empty()) {
    const size_t take = std::min(cap, pending_read_.size());
    std::memcpy(out, pending_read_.data(), take);
    pending_read_.erase(0, take);
    got = take;
    return true;
  }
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
  const int64_t handshake_deadline =
      monotonic_ms() + (timeout_ms > 0 ? timeout_ms : 2000);
  std::string headers;
  while (headers.find("\r\n\r\n") == std::string::npos) {
    const int64_t left = handshake_deadline - monotonic_ms();
    if (left <= 0) {
      close();
      error = "websocket handshake timeout";
      return false;
    }
    char buf[512];
    size_t got = 0;
    bool eof = false;
    if (!read_some(buf, sizeof(buf), static_cast<int>(left), got, error,
                   &eof)) {
      close();
      return false;
    }
    if (got == 0) {
      close();
      error = eof ? "connection closed" : "websocket handshake timeout";
      return false;
    }
    headers.append(buf, got);
    if (headers.size() > 8192) {
      close();
      error = "websocket handshake too large";
      return false;
    }
  }
  const size_t header_end = headers.find("\r\n\r\n");
  if (header_end != std::string::npos && headers.size() > header_end + 4) {
    pending_read_ = headers.substr(header_end + 4);
    headers.resize(header_end + 4);
  }
  const size_t line_end = headers.find("\r\n");
  const std::string status = headers.substr(0, line_end);
  const size_t first_space = status.find(' ');
  const size_t code_pos = first_space == std::string::npos
                              ? std::string::npos
                              : status.find_first_not_of(' ', first_space);
  const bool status_101 =
      status.compare(0, 5, "HTTP/") == 0 && code_pos != std::string::npos &&
      status.compare(code_pos, 3, "101") == 0 &&
      (code_pos + 3 == status.size() || status[code_pos + 3] == ' ');
  if (!status_101) {
    close();
    error = "websocket upgrade refused: " + status;
    return false;
  }
  if (!header_has_token(headers, "upgrade", "websocket") ||
      !header_has_token(headers, "connection", "upgrade")) {
    close();
    error = "websocket upgrade headers missing";
    return false;
  }
  return true;
}

void WebSocketClient::close() {
  tcp_.close();
  tls_.close();
  pending_read_.clear();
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
  std::string message;
  bool assembling = false;
  for (int attempt = 0; attempt < 64; ++attempt) {
    unsigned char head[2] = {};
    if (!read_exact(head, 2, timeout_ms, error)) return false;
    const bool fin = (head[0] & 0x80) != 0;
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
      if (assembling) {
        error = "unexpected websocket text frame";
        return false;
      }
      message = std::move(payload);
      if (fin) {
        text = std::move(message);
        return true;
      }
      assembling = true;
      continue;
    }
    if (opcode == 0x0) {
      if (!assembling) {
        error = "unexpected websocket continuation frame";
        return false;
      }
      if (message.size() + payload.size() > 65536) {
        error = "websocket message too large";
        return false;
      }
      message += payload;
      if (fin) {
        text = std::move(message);
        return true;
      }
    }
  }
  error = "websocket frame limit";
  return false;
}

} // namespace ps5vol::host
