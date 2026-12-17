// SPDX-License-Identifier: GPL-3.0-or-later
/* Pure discovery parsing helpers, shared with host tests. */
#pragma once

#include "settings_util.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ps5vol::discover {

/* Match rule shared by built-in adapters and custom profile `discovery`
 * blocks. Each non-empty category is a list of case-insensitive substrings
 * (any pattern in a category may match); every configured category must
 * match. A rule with no patterns matches nothing. */
struct DiscoveryRule {
  std::vector<std::string> manufacturer;
  std::vector<std::string> model;
  std::vector<std::string> name;
};

inline bool discovery_rule_has_patterns(const DiscoveryRule &rule) {
  return !rule.manufacturer.empty() || !rule.model.empty() ||
         !rule.name.empty();
}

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

inline bool
discovery_pattern_list_matches(const std::string &value,
                               const std::vector<std::string> &patterns) {
  if (patterns.empty()) return true;
  const std::string haystack = lower(value);
  for (const std::string &pattern : patterns) {
    const std::string needle = lower(pattern);
    if (!needle.empty() && haystack.find(needle) != std::string::npos)
      return true;
  }
  return false;
}

inline bool discovery_rule_matches(const DiscoveryRule &rule,
                                   const std::string &manufacturer,
                                   const std::string &model,
                                   const std::string &name) {
  if (!discovery_rule_has_patterns(rule)) return false;
  return discovery_pattern_list_matches(manufacturer, rule.manufacturer) &&
         discovery_pattern_list_matches(model, rule.model) &&
         discovery_pattern_list_matches(name, rule.name);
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

enum class ChunkedStatus { Incomplete, Complete, Invalid };

/* Incremental HTTP/1.1 chunked-body parser. Distinguishes an incomplete
 * prefix (wait for more bytes) from malformed framing. Trailers are accepted
 * but ignored; the terminating empty line after the zero chunk is required. */
inline ChunkedStatus parse_chunked_body(std::string_view in,
                                        std::string *out = nullptr) {
  if (out) out->clear();
  size_t pos = 0;
  for (;;) {
    const size_t line_end = in.find("\r\n", pos);
    if (line_end == std::string_view::npos) return ChunkedStatus::Incomplete;
    std::string_view size_line = in.substr(pos, line_end - pos);
    const size_t semi = size_line.find(';');
    if (semi != std::string_view::npos) size_line = size_line.substr(0, semi);
    size_t a = 0, b = size_line.size();
    while (a < b && (size_line[a] == ' ' || size_line[a] == '\t'))
      ++a;
    while (b > a && (size_line[b - 1] == ' ' || size_line[b - 1] == '\t'))
      --b;
    if (a >= b) return ChunkedStatus::Invalid;
    size_t chunk = 0;
    for (size_t i = a; i < b; ++i) {
      const char c = size_line[i];
      int digit = -1;
      if (c >= '0' && c <= '9')
        digit = c - '0';
      else if (c >= 'a' && c <= 'f')
        digit = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        digit = c - 'A' + 10;
      if (digit < 0 || chunk > (static_cast<size_t>(-1) - (size_t)digit) / 16)
        return ChunkedStatus::Invalid;
      chunk = chunk * 16 + (size_t)digit;
    }
    pos = line_end + 2;
    if (chunk == 0) {
      /* Zero or more trailer field lines, then an empty line. */
      for (;;) {
        const size_t trailer_end = in.find("\r\n", pos);
        if (trailer_end == std::string::npos) return ChunkedStatus::Incomplete;
        if (trailer_end == pos) return ChunkedStatus::Complete;
        const size_t colon = in.find(':', pos);
        if (colon == std::string::npos || colon >= trailer_end)
          return ChunkedStatus::Invalid;
        pos = trailer_end + 2;
      }
    }
    if (chunk > in.size() - pos) return ChunkedStatus::Incomplete;
    if (out) out->append(in.data() + pos, chunk);
    pos += chunk;
    if (in.size() - pos < 2) return ChunkedStatus::Incomplete;
    if (in[pos] != '\r' || in[pos + 1] != '\n') return ChunkedStatus::Invalid;
    pos += 2;
  }
}

/* Decodes a complete HTTP/1.1 chunked transfer-coded body. */
inline bool decode_chunked_body(std::string_view in, std::string &out) {
  std::string decoded;
  if (parse_chunked_body(in, &decoded) != ChunkedStatus::Complete) {
    out.clear();
    return false;
  }
  out.swap(decoded);
  return true;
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

enum class HttpParseStatus { NeedMore, Ok, Invalid };

struct HttpResponseHead {
  bool chunked = false;
  bool has_content_length = false;
  size_t content_length = 0;
  bool needs_eof = true;
  size_t body_offset = 0;
};

/* Parses an HTTP response status line and headers once; body framing is
 * described by the returned head. */
inline HttpParseStatus parse_http_response_head(const std::string &raw,
                                                HttpResponseHead &out) {
  out = HttpResponseHead{};
  const size_t header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos) return HttpParseStatus::NeedMore;
  const size_t first_eol = raw.find('\n');
  const std::string status =
      first_eol == std::string::npos || first_eol > header_end
          ? raw.substr(0, header_end)
          : raw.substr(0, first_eol);
  if (!http_status_is_200(status)) return HttpParseStatus::Invalid;
  const std::string headers = raw.substr(0, header_end);
  std::string te;
  if (extract_header(headers, "transfer-encoding", te) &&
      lower(te).find("chunked") != std::string::npos) {
    out.chunked = true;
  } else {
    std::string cl;
    if (extract_header(headers, "content-length", cl) &&
        ps5vol::web::parse_content_length(cl, &out.content_length))
      out.has_content_length = true;
  }
  out.needs_eof = !out.chunked && !out.has_content_length;
  out.body_offset = header_end + 4;
  return HttpParseStatus::Ok;
}

/* Evaluates a complete or partial HTTP response. Close-delimited responses
 * are treated as complete with whatever body bytes are present. */
inline HttpParseStatus evaluate_http_response(const std::string &raw,
                                              std::string *body = nullptr) {
  HttpResponseHead head;
  const HttpParseStatus hs = parse_http_response_head(raw, head);
  if (hs != HttpParseStatus::Ok) return hs;
  const size_t body_len = raw.size() - head.body_offset;
  if (head.chunked) {
    std::string decoded;
    const ChunkedStatus cs = parse_chunked_body(
        std::string_view(raw).substr(head.body_offset), &decoded);
    if (cs == ChunkedStatus::Incomplete) return HttpParseStatus::NeedMore;
    if (cs == ChunkedStatus::Invalid) return HttpParseStatus::Invalid;
    if (body) *body = std::move(decoded);
    return HttpParseStatus::Ok;
  }
  if (head.has_content_length) {
    if (body_len < head.content_length) return HttpParseStatus::NeedMore;
    if (body) *body = raw.substr(head.body_offset, head.content_length);
    return HttpParseStatus::Ok;
  }
  if (body) *body = raw.substr(head.body_offset);
  return HttpParseStatus::Ok;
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

inline std::string xml_attribute(const std::string &xml, const char *tag,
                                 const char *attr) {
  const std::string open_start = std::string("<") + tag;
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
    const std::string tag_text = xml.substr(after, gt - after);
    const std::string needle = std::string(attr) + "=";
    size_t search = 0;
    while ((search = tag_text.find(needle, search)) != std::string::npos) {
      if (search > 0 && !xml_is_space(tag_text[search - 1])) {
        search += needle.size();
        continue;
      }
      size_t value_pos = search + needle.size();
      if (value_pos >= tag_text.size()) return "";
      const char quote = tag_text[value_pos];
      if (quote != '"' && quote != '\'') return "";
      const size_t end = tag_text.find(quote, value_pos + 1);
      if (end == std::string::npos) return "";
      return xml_decode(tag_text.substr(value_pos + 1, end - value_pos - 1));
    }
    pos = gt + 1;
  }
  return "";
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
