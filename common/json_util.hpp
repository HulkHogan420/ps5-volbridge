/* Minimal JSON string escaping shared by the settings server and discovery. */
#pragma once

#include <cstdio>
#include <string>

namespace ps5vol {

inline std::string json_escape(const std::string &in) {
  std::string out;
  out.reserve(in.size() + 16);
  for (const unsigned char c : in) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        char buf[8];
        snprintf(buf, sizeof(buf), "\\u%04x", c);
        out += buf;
      } else {
        out.push_back(static_cast<char>(c));
      }
      break;
    }
  }
  return out;
}

} // namespace ps5vol
