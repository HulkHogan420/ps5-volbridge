// SPDX-License-Identifier: GPL-3.0-or-later
/* Host-testable pending queues for transient watcher UDP send failures. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ps5vol::watcher {

inline constexpr size_t kPendingEventMax = 8;
inline constexpr int64_t kPendingSendMaxAgeMs = 500;

class PendingEvents {
public:
  void clear() {
    count_ = 0;
    since_ms_ = 0;
  }
  bool empty() const { return count_ == 0; }

  void push(char event, int64_t now_ms) {
    if (count_ == 0) since_ms_ = now_ms;
    if (count_ == kPendingEventMax) {
      std::memmove(events_, events_ + 1, kPendingEventMax - 1);
      --count_;
    }
    events_[count_++] = event;
  }

  /* Copies the oldest event if one exists and is not stale. */
  bool front(int64_t now_ms, char *event) {
    if (count_ == 0) return false;
    if (now_ms - since_ms_ > kPendingSendMaxAgeMs) {
      clear();
      return false;
    }
    if (event) *event = events_[0];
    return true;
  }

  void pop_front() {
    if (count_ == 0) return;
    if (count_ > 1) std::memmove(events_, events_ + 1, count_ - 1);
    --count_;
    if (count_ == 0) since_ms_ = 0;
  }

private:
  char events_[kPendingEventMax] = {};
  size_t count_ = 0;
  int64_t since_ms_ = 0;
};

class PendingRaw {
public:
  void clear() {
    pending_ = false;
    since_ms_ = 0;
  }
  bool pending() const { return pending_; }

  void store(const unsigned char packet[8], int64_t now_ms) {
    std::memcpy(packet_, packet, sizeof(packet_));
    pending_ = true;
    since_ms_ = now_ms;
  }

  /* Copies the latest snapshot if present and not stale. */
  bool copy(int64_t now_ms, unsigned char out[8]) {
    if (!pending_) return false;
    if (now_ms - since_ms_ > kPendingSendMaxAgeMs) {
      clear();
      return false;
    }
    if (out) std::memcpy(out, packet_, sizeof(packet_));
    return true;
  }

private:
  bool pending_ = false;
  unsigned char packet_[8] = {};
  int64_t since_ms_ = 0;
};

} // namespace ps5vol::watcher
