// SPDX-License-Identifier: GPL-3.0-or-later
#include "raw_capture_util.hpp"

#include <cassert>
#include <cstdio>

using namespace ps5vol;

int main() {
  assert(next_raw_session_id(0) == 1);
  assert(next_raw_session_id(1) == 2);
  assert(next_raw_session_id(0xffffffffu) == 1); // skip zero on wrap

  assert(raw_session_accepts(3, 3, true));
  assert(!raw_session_accepts(3, 2, true));
  assert(raw_session_accepts(3, 0, true));  // explicit fallback
  assert(raw_session_accepts(3, 2, false)); // legacy untagged
  assert(raw_session_accepts(0, 0, false));

  char packet[5] = {};
  encode_raw_start_packet(packet, 0x12345678u);
  assert(packet[0] == 'S');
  assert(decode_raw_start_session(packet, sizeof(packet)) == 0x12345678u);
  assert(decode_raw_start_session(packet, 4) == 0);
  assert(decode_raw_start_session(nullptr, 5) == 0);
  packet[0] = 'A';
  assert(decode_raw_start_session(packet, sizeof(packet)) == 0);

  printf("raw capture util tests passed\n");
  return 0;
}
