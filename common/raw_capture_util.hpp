// SPDX-License-Identifier: GPL-3.0-or-later
/* Pure helpers for the press-to-bind raw capture session protocol shared by
 * the host worker, ShellUI watcher and host tests. */
#pragma once

#include "loopback_protocol.hpp"

#include <cstddef>
#include <cstdint>

namespace ps5vol {

/* Session IDs are nonzero and wrap to 1. Zero means legacy/fallback. */
inline uint32_t next_raw_session_id(uint32_t current) {
  const uint32_t next = current + 1;
  return next == 0 ? 1 : next;
}

/* Tagged packets from a previous session are ignored; untagged 4-byte legacy
 * packets and tagged session 0 (explicit watcher fallback) are accepted. */
inline bool raw_session_accepts(uint32_t host_session, uint32_t packet_session,
                                bool tagged) {
  if (!tagged) return true;
  if (packet_session == 0) return true;
  return packet_session == host_session;
}

/* 'S' + little-endian session ID. */
inline void encode_raw_start_packet(char out[5], uint32_t session) {
  out[0] = loopback::kControlStart;
  out[1] = static_cast<char>(session & 0xff);
  out[2] = static_cast<char>((session >> 8) & 0xff);
  out[3] = static_cast<char>((session >> 16) & 0xff);
  out[4] = static_cast<char>((session >> 24) & 0xff);
}

inline uint32_t decode_raw_start_session(const char *data, size_t len) {
  if (!data || len < 5 || data[0] != loopback::kControlStart) return 0;
  const auto *bytes = reinterpret_cast<const unsigned char *>(data);
  return static_cast<uint32_t>(bytes[1]) |
         (static_cast<uint32_t>(bytes[2]) << 8) |
         (static_cast<uint32_t>(bytes[3]) << 16) |
         (static_cast<uint32_t>(bytes[4]) << 24);
}

} // namespace ps5vol
