// SPDX-License-Identifier: GPL-3.0-or-later
/* Shared loopback UDP protocol constants between the host worker and the
 * ShellUI watcher. Keep ports, tokens and packet sizes in one place so host,
 * watcher and host tests cannot drift apart. */
#pragma once

#include <cstddef>
#include <cstdint>

namespace ps5vol::loopback {

inline constexpr uint16_t kEventPort = 39032;
inline constexpr uint16_t kRawPort = 39033;
inline constexpr uint16_t kRawControlPort = 39034;

inline constexpr int64_t kRawCaptureMs = 2000;

/* Event tokens from the watcher: positive selected axis is stick-down, so
 * 'D' (negative Y) maps to volume-up and 'U' (positive Y) to volume-down. */
inline constexpr char kTokenVolumeUp = 'D';
inline constexpr char kTokenVolumeDown = 'U';
inline constexpr char kTokenMute = 'M';

/* Raw-capture control tokens (see raw_capture_util.hpp for session IDs). */
inline constexpr char kControlStart = 'S';
inline constexpr char kControlRefresh = 'A';

inline constexpr size_t kRawLegacyPacketBytes = 4;
inline constexpr size_t kRawPacketBytes = 8;
inline constexpr size_t kRawStartPacketBytes = 5;

} // namespace ps5vol::loopback
