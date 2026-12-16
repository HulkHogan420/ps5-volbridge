// SPDX-License-Identifier: GPL-3.0-or-later
#include "button_table.hpp"
#include <cassert>
#include <cstdio>
#include <set>
#include <string>

using namespace ps5vol;

int main() {
  assert(kButtonCount == 17);
  uint32_t all = 0;
  std::set<std::string> ids;
  for (const ButtonDef &b : kButtons) {
    assert(b.id && *b.id && b.label && *b.label);
    assert(ids.insert(b.id).second);
    assert(b.bit != 0 && (b.bit & (b.bit - 1)) == 0); /* one bit per button */
    all |= b.bit;
  }
  assert(all == kSupportedMask);

  assert(canonical_modifier("").empty());
  assert(canonical_modifier("   ").empty());
  assert(canonical_modifier("r3") == "r3");
  assert(canonical_modifier("  l1_r1  ") == "l1+r1");
  assert(canonical_modifier("l1r1") == "l1+r1");
  assert(canonical_modifier("touch_pad") == "touchpad");
  assert(canonical_modifier("l1 + r1") == "l1+r1");
  assert(canonical_modifier("l1++r1") == "l1+r1");
  assert(canonical_modifier("options+l2") == "l2+options");
  assert(canonical_modifier("r3+r3") == "r3");
  assert(canonical_modifier("up+down+left+right") == "up+down+left+right");
  assert(canonical_modifier("up+down+left+right+r3").empty());
  assert(canonical_modifier("l1+bogus").empty());
  assert(canonical_modifier("+").empty());

  uint32_t mask = 0;
  assert(modifier_mask("l1+r1", mask) && mask == (kL1 | kR1));
  assert(modifier_mask("touchpad", mask) && mask == kTouchPad);
  assert(modifier_mask("r3+r3", mask) && mask == kR3);
  assert(modifier_mask("l2+options", mask) && mask == (kL2 | kOptions));
  assert(modifier_mask("up+down+left+right", mask) &&
         mask == (kUp | kDown | kLeft | kRight));
  mask = 0xdeadbeefU;
  assert(!modifier_mask("bogus", mask));
  assert(!modifier_mask("up+down+left+right+r3", mask));

  assert(modifier_conflicts_with_axis("up", "dpad"));
  assert(modifier_conflicts_with_axis("down+l1", "dpad"));
  assert(modifier_conflicts_with_axis("d-pad", "right_y") == false);
  assert(!modifier_conflicts_with_axis("l1+r1", "dpad"));
  assert(!modifier_conflicts_with_axis("r3", "dpad"));
  assert(!modifier_conflicts_with_axis("l1+up", "right_y"));
  assert(!modifier_conflicts_with_axis("bogus", "dpad"));

  printf("button table tests passed\n");
  return 0;
}
