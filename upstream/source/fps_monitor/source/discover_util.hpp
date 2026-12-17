// SPDX-License-Identifier: GPL-3.0-or-later
/* Pure discovery parsing helpers, shared with host tests. */
#pragma once

#include "settings_util.hpp"

#include <cstddef>
#include <string>

namespace ps5vol::discover {

inline std::string trim(const std::string &s) {
  size_t a = 0;
  while (a < s.size() &&
         (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
    ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                   s[b - 1] == '\n'))
    --b;
  return s.substr(a, b - a);
}

inline std::string lower(std::string s) {
  for (char &c : s) {
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  }
  return s;
}

inline bool contains_ci(const std::string &haystack, const char *needle) {
  return lower(haystack).find(lower(needle)) != std::string::npos;
}

inline bool extract_header(const std::string &text, const char *name,
                           std::string &out) {
  const std::string lname = lower(name);
  size_t pos = 0;
  while (pos < text.size()) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) eol = text.size();
    std::string line = text.substr(pos, eol - pos);
    const size_t colon = line.find(':');
    if (colon != std::string::npos &&
        lower(trim(line.substr(0, colon))) == lname) {
      out = trim(line.substr(colon + 1));
      return true;
    }
    pos = eol + 1;
  }
  return false;
}

inline bool parse_http_url(const std::string &url, std::string &ip, int &port,
                           std::string &path) {
  static const char kScheme[] = "http://";
  if (url.size() < sizeof(kScheme) - 1 ||
      lower(url.substr(0, sizeof(kScheme) - 1)) != kScheme)
    return false;
  const std::string rest = url.substr(sizeof(kScheme) - 1);
  const size_t slash = rest.find('/');
  const std::string authority =
      slash == std::string::npos ? rest : rest.substr(0, slash);
  path = slash == std::string::npos ? "/" : rest.substr(slash);
  const size_t colon = authority.rfind(':');
  std::string host = authority;
  port = 80;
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
  if (!ps5vol::web::valid_lan_ipv4(host)) return false;
  ip = host;
  return true;
}

/* Decodes an HTTP/1.1 chunked transfer-coded body (trailers ignored). */
inline bool decode_chunked_body(const std::string &in, std::string &out) {
  out.clear();
  size_t pos = 0;
  while (pos < in.size()) {
    const size_t line_end = in.find("\r\n", pos);
    if (line_end == std::string::npos) return false;
    std::string size_line = in.substr(pos, line_end - pos);
    const size_t semi = size_line.find(';');
    if (semi != std::string::npos) size_line.resize(semi);
    size_t a = 0, b = size_line.size();
    while (a < b && (size_line[a] == ' ' || size_line[a] == '\t'))
      ++a;
    while (b > a && (size_line[b - 1] == ' ' || size_line[b - 1] == '\t'))
      --b;
    if (a >= b) return false;
    size_t chunk = 0;
    bool ok = true;
    for (size_t i = a; i < b && ok; ++i) {
      const char c = size_line[i];
      int digit = -1;
      if (c >= '0' && c <= '9')
        digit = c - '0';
      else if (c >= 'a' && c <= 'f')
        digit = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        digit = c - 'A' + 10;
      if (digit < 0 || chunk > (static_cast<size_t>(-1) - (size_t)digit) / 16)
        ok = false;
      else
        chunk = chunk * 16 + (size_t)digit;
    }
    if (!ok) return false;
    pos = line_end + 2;
    if (chunk == 0) return true;
    if (chunk > in.size() - pos) return false;
    out.append(in, pos, chunk);
    pos += chunk;
    if (pos + 2 > in.size() || in[pos] != '\r' || in[pos + 1] != '\n')
      return false;
    pos += 2;
  }
  return false;
}

inline bool http_status_is_200(const std::string &status_line) {
  const std::string s = trim(status_line);
  if (s.size() < 12 || lower(s.substr(0, 5)) != "http/") return false;
  size_t sp = s.find(' ');
  if (sp == std::string::npos) return false;
  while (sp < s.size() && s[sp] == ' ')
    ++sp;
  if (sp + 3 > s.size() || s.compare(sp, 3, "200") != 0) return false;
  return sp + 3 == s.size() || s[sp + 3] == ' ' || s[sp + 3] == '\t';
}

inline bool xml_is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline void xml_append_utf8(unsigned long cp, std::string &out) {
  if (cp < 0x80) {
    out.push_back((char)cp);
  } else if (cp < 0x800) {
    out.push_back((char)(0xC0 | (cp >> 6)));
    out.push_back((char)(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back((char)(0xE0 | (cp >> 12)));
    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back((char)(0x80 | (cp & 0x3F)));
  } else {
    out.push_back((char)(0xF0 | (cp >> 18)));
    out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back((char)(0x80 | (cp & 0x3F)));
  }
}

inline std::string xml_decode(const std::string &s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out.push_back(s[i]);
      continue;
    }
    const size_t semi = s.find(';', i + 1);
    if (semi == std::string::npos || semi - i > 12) {
      out.push_back('&');
      continue;
    }
    const std::string entity = s.substr(i + 1, semi - i - 1);
    bool decoded = true;
    if (entity == "lt")
      out.push_back('<');
    else if (entity == "gt")
      out.push_back('>');
    else if (entity == "quot")
      out.push_back('"');
    else if (entity == "apos")
      out.push_back('\'');
    else if (entity == "amp")
      out.push_back('&');
    else if (entity.size() >= 2 && entity[0] == '#') {
      unsigned long cp = 0;
      bool ok = true;
      if (entity[1] == 'x' || entity[1] == 'X') {
        if (entity.size() < 3) ok = false;
        for (size_t k = 2; ok && k < entity.size(); ++k) {
          const char c = entity[k];
          int v = -1;
          if (c >= '0' && c <= '9')
            v = c - '0';
          else if (c >= 'a' && c <= 'f')
            v = c - 'a' + 10;
          else if (c >= 'A' && c <= 'F')
            v = c - 'A' + 10;
          if (v < 0)
            ok = false;
          else
            cp = cp * 16 + (unsigned long)v;
          if (cp > 0x10FFFF) ok = false;
        }
      } else {
        for (size_t k = 1; ok && k < entity.size(); ++k) {
          const char c = entity[k];
          if (c < '0' || c > '9')
            ok = false;
          else
            cp = cp * 10 + (unsigned long)(c - '0');
          if (cp > 0x10FFFF) ok = false;
        }
      }
      if (!ok || cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF))
        decoded = false;
      else
        xml_append_utf8(cp, out);
    } else {
      decoded = false;
    }
    if (!decoded) {
      out.push_back('&');
      continue;
    }
    i = semi;
  }
  return out;
}

inline std::string xml_tag(const std::string &xml, const char *tag) {
  const std::string open_start = std::string("<") + tag;
  const std::string close_start = std::string("</") + tag;
  size_t pos = 0;
  while ((pos = xml.find(open_start, pos)) != std::string::npos) {
    const size_t after = pos + open_start.size();
    if (after >= xml.size() ||
        (xml[after] != '>' && xml[after] != '/' && !xml_is_space(xml[after]))) {
      pos = after;
      continue;
    }
    const size_t gt = xml.find('>', after);
    if (gt == std::string::npos) return "";
    if (gt > 0 && xml[gt - 1] == '/') {
      pos = gt + 1;
      continue;
    }
    const size_t value_start = gt + 1;
    const size_t close = xml.find(close_start, value_start);
    if (close == std::string::npos) return "";
    size_t close_after = close + close_start.size();
    while (close_after < xml.size() && xml_is_space(xml[close_after]))
      ++close_after;
    if (close_after >= xml.size() || xml[close_after] != '>') {
      pos = after;
      continue;
    }
    return xml_decode(trim(xml.substr(value_start, close - value_start)));
  }
  return "";
}

} // namespace ps5vol::discover
