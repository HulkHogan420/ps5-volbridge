// SPDX-License-Identifier: GPL-3.0-or-later
#include "pending_send.hpp"

#include <cassert>
#include <cstdio>

using namespace ps5vol::watcher;

int main() {
  PendingEvents events;
  char ch = 0;
  assert(events.empty());
  assert(!events.front(1000, &ch));
  events.push('U', 1000);
  events.push('D', 1001);
  assert(!events.empty());
  assert(events.front(1200, &ch) && ch == 'U');
  events.pop_front();
  assert(events.front(1200, &ch) && ch == 'D');
  events.pop_front();
  assert(events.empty());

  // Queue overflow drops the oldest event and keeps order.
  for (size_t i = 0; i < kPendingEventMax; ++i)
    events.push(static_cast<char>('a' + i), 2000);
  events.push('Z', 2001);
  assert(events.front(2002, &ch) && ch == 'b');
  for (size_t i = 1; i < kPendingEventMax; ++i) {
    events.pop_front();
    assert(events.front(2002, &ch));
  }
  assert(ch == 'Z');
  events.pop_front();
  assert(events.empty());

  // Each pending event is aged from its own enqueue time, not the oldest
  // event that has since been popped.
  events.push('A', 1000);
  events.push('B', 1500);
  events.pop_front();
  assert(events.front(1501, &ch) && ch == 'B');
  events.pop_front();

  // Stale pending events are discarded.
  events.push('M', 3000);
  assert(!events.front(3000 + kPendingSendMaxAgeMs + 1, &ch));
  assert(events.empty());

  PendingRaw raw;
  unsigned char packet[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  unsigned char out[8] = {};
  assert(!raw.copy(1000, out));
  raw.store(packet, 1000);
  assert(raw.pending());
  unsigned char newer[8] = {9, 8, 7, 6, 5, 4, 3, 2};
  raw.store(newer, 1200);
  assert(raw.copy(1300, out));
  assert(out[0] == 9 && out[7] == 2);
  assert(!raw.copy(1200 + kPendingSendMaxAgeMs + 1, out));
  assert(!raw.pending());

  printf("pending send tests passed\n");
  return 0;
}
