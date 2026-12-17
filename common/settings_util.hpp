// SPDX-License-Identifier: GPL-3.0-or-later
/* Pure helpers shared by the settings server and host tests.
 *
 * Kept free of PS5/Mono dependencies so the validation, form parsing and
 * Host/Origin checks can be unit-tested on a normal Linux host.
 */
#pragma once

#include <arpa/inet.h>
#include <sys/socket.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <string>

namespace ps5vol::web {

inline void trim_string(std::string &s) {
  size_t start = 0;
  while (start < s.size() && (s[start] == ' ' || s[start] == '\t' ||
                              s[start] == '\r' || s[start] == '\n'))
    ++start;
  size_t end = s.size();
  while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' ||
                         s[end - 1] == '\r' || s[end - 1] == '\n'))
    --end;
  s = s.substr(start, end - start);
}

inline std::string lower_ascii(std::string s) {
  for (char &c : s) {
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  }
  return s;
}

/* Compare two small secrets without early exits on the first mismatched byte.
 */
inline bool constant_time_equal(const std::string &a, const std::string &b) {
  const size_t max_len = a.size() > b.size() ? a.size() : b.size();
  unsigned char diff = static_cast<unsigned char>(a.size() != b.size());
  for (size_t i = 0; i < max_len; ++i) {
    const unsigned char ca =
        i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
    const unsigned char cb =
        i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
    diff = static_cast<unsigned char>(diff | (ca ^ cb));
  }
  return diff == 0;
}

/* IPv4 unicast addresses acceptable as a LAN target: rejects 0/8, loopback,
 * link-local, and multicast/broadcast-class (>=224/8) ranges. */
inline bool valid_unicast_ipv4(const std::string &text) {
  if (text.find('\0') != std::string::npos) return false;
  in_addr addr{};
  if (inet_pton(AF_INET, text.c_str(), &addr) != 1) return false;
  const uint32_t h = ntohl(addr.s_addr);
  const uint32_t first = h >> 24;
  if (first == 0 || first == 127 || first >= 224) return false;
  if (h >= 0xA9FE0000u && h <= 0xA9FEFFFFu) /* 169.254.0.0/16 */
    return false;
  return true;
}

/* Kept as a separate name for discovery call sites; same LAN-only rules. */
inline bool valid_lan_ipv4(const std::string &text) {
  return valid_unicast_ipv4(text);
}

/* Optional settings PIN: 4-64 visible ASCII characters, no spaces. */
inline bool valid_pin(const std::string &pin) {
  if (pin.size() < 4 || pin.size() > 64) return false;
  for (const unsigned char c : pin) {
    if (c < 0x21 || c > 0x7e) return false;
  }
  return true;
}

inline std::string url_decode(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    const char c = in[i];
    if (c == '+') {
      out.push_back(' ');
    } else if (c == '%' && i + 2 < in.size()) {
      auto hex = [](char x) -> int {
        if (x >= '0' && x <= '9') return x - '0';
        if (x >= 'a' && x <= 'f') return x - 'a' + 10;
        if (x >= 'A' && x <= 'F') return x - 'A' + 10;
        return -1;
      };
      const int hi = hex(in[i + 1]), lo = hex(in[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back((char)((hi << 4) | lo));
        i += 2;
      } else {
        out.push_back(c);
      }
    } else {
      out.push_back(c);
    }
  }
  return out;
}

inline bool form_get(const std::string &body, const char *key,
                     std::string &out) {
  size_t pos = 0;
  while (pos <= body.size()) {
    size_t amp = body.find('&', pos);
    if (amp == std::string::npos) amp = body.size();
    const std::string pair = body.substr(pos, amp - pos);
    const size_t eq = pair.find('=');
    if (eq != std::string::npos && url_decode(pair.substr(0, eq)) == key) {
      out = url_decode(pair.substr(eq + 1));
      return true;
    }
    if (amp == body.size()) break;
    pos = amp + 1;
  }
  return false;
}

inline std::string normalize_axis(const std::string &raw) {
  std::string s = raw;
  trim_string(s);
  if (s == "right_y" || s == "left_y" || s == "dpad") return s;
  if (s == "right") return "right_y";
  if (s == "left") return "left_y";
  if (s == "d-pad") return "dpad";
  return "";
}

/* Case-insensitive header lookup (first match), value trimmed. */
inline bool header_value(const char *headers, size_t len, const char *name,
                         std::string &out) {
  const size_t name_len = strlen(name);
  size_t pos = 0;
  while (pos < len) {
    size_t eol = pos;
    while (eol < len &&
           !(eol + 1 < len && headers[eol] == '\r' && headers[eol + 1] == '\n'))
      ++eol;
    const size_t line_len = eol - pos;
    if (line_len > name_len &&
        strncasecmp(headers + pos, name, name_len) == 0 &&
        headers[pos + name_len] == ':') {
      size_t a = pos + name_len + 1;
      size_t b = pos + line_len;
      while (a < b && (headers[a] == ' ' || headers[a] == '\t'))
        ++a;
      while (b > a && (headers[b - 1] == ' ' || headers[b - 1] == '\t'))
        --b;
      out.assign(headers + a, b - a);
      return true;
    }
    pos = (eol + 1 < len) ? eol + 2 : len;
  }
  return false;
}

inline int header_count(const char *headers, size_t len, const char *name) {
  const size_t name_len = strlen(name);
  int count = 0;
  size_t pos = 0;
  while (pos < len) {
    size_t eol = pos;
    while (eol < len &&
           !(eol + 1 < len && headers[eol] == '\r' && headers[eol + 1] == '\n'))
      ++eol;
    const size_t line_len = eol - pos;
    if (line_len > name_len &&
        strncasecmp(headers + pos, name, name_len) == 0 &&
        headers[pos + name_len] == ':')
      ++count;
    pos = (eol + 1 < len) ? eol + 2 : len;
  }
  return count;
}

/* Strict non-negative decimal Content-Length value. */
inline bool parse_content_length(const std::string &text, size_t *out) {
  if (!out || text.empty()) return false;
  size_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    const unsigned digit = (unsigned)(c - '0');
    if (value > (SIZE_MAX - digit) / 10) return false;
    value = value * 10 + digit;
  }
  *out = value;
  return true;
}

/* Host header sanity: allow localhost or an IPv4 literal, with optional
 * :port. Rejecting arbitrary DNS names blocks browser DNS-rebinding attempts
 * from treating an attacker domain as the PS5 origin. */
inline bool host_allowed(const std::string &host_header) {
  if (host_header.empty() || host_header.find('\0') != std::string::npos)
    return false;
  std::string hostname = host_header;
  const size_t colon = host_header.rfind(':');
  if (colon != std::string::npos) {
    if (host_header.find(':') != colon)
      return false; /* IPv6 literals are not served on the IPv4 listener */
    hostname = host_header.substr(0, colon);
    const std::string port = host_header.substr(colon + 1);
    if (port.empty() || port.size() > 5) return false;
    int p = 0;
    for (const char c : port) {
      if (c < '0' || c > '9') return false;
      p = p * 10 + (c - '0');
    }
    if (p < 1 || p > 65535) return false;
  }
  hostname = lower_ascii(hostname);
  if (hostname == "localhost") return true;
  in_addr addr{};
  return inet_pton(AF_INET, hostname.c_str(), &addr) == 1;
}

/* Browsers send Origin or Referer on cross-origin form/fetch POSTs. Reject a
 * POST whose Origin/Referer is present and does not match http://<Host>.
 * Non-browser clients (curl, install.sh) send neither and remain allowed. */
inline bool same_origin_post(const char *headers, size_t len) {
  if (header_count(headers, len, "Origin") > 1 ||
      header_count(headers, len, "Referer") > 1 ||
      header_count(headers, len, "Host") > 1 ||
      header_count(headers, len, "Sec-Fetch-Site") > 1)
    return false;
  std::string origin, referer, host, fetch_site;
  const bool has_origin = header_value(headers, len, "Origin", origin);
  const bool has_referer = header_value(headers, len, "Referer", referer);
  const bool has_host = header_value(headers, len, "Host", host);
  if (header_value(headers, len, "Sec-Fetch-Site", fetch_site) &&
      lower_ascii(fetch_site) == "cross-site")
    return false;
  if (!has_origin && !has_referer) return true;
  if (!has_host || !host_allowed(host)) return false;
  std::string source;
  if (has_origin) {
    if (lower_ascii(origin).rfind("http://", 0) != 0) return false;
    source = origin;
  } else {
    if (lower_ascii(referer).rfind("http://", 0) != 0) return false;
    const size_t scheme = referer.find("://");
    if (scheme == std::string::npos) return false;
    const size_t start = scheme + 3;
    const size_t slash = referer.find('/', start);
    source =
        referer.substr(0, slash == std::string::npos ? referer.size() : slash);
  }
  if (source.empty()) return false;
  return lower_ascii(source) == lower_ascii("http://" + host);
}

} // namespace ps5vol::web
