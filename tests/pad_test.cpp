#include "vol_watcher.hpp"
#include <cassert>
#include <cstdio>
using namespace ps5vol;
static int step(PadState &s, unsigned b, const Controls &c, float ry, float ly,
                long long t, char *out = nullptr) {
  char e[4];
  int n = pad_update(s, b, c, ry, ly, t, e);
  if (out && n) *out = e[0];
  return n;
}
int main() {
  Controls def; // r3 + right_y
  PadState s;
  assert(step(s, kR3, def, 0.0f, 0.0f, 0) == 0);
  assert(step(s, kR3, def, 0.8f, 0.0f, 100) == 1);
  assert(step(s, kR3, def, 0.8f, 0.0f, 499) == 0);
  assert(step(s, kR3, def, 0.8f, 0.0f, 500) == 1);
  assert(step(s, kR3, def, 0.8f, 0.0f, 650) == 1);
  assert(step(s, kR3, def, 0.5f, 0.0f, 700) == 0);
  assert(step(s, kR3, def, 0.1f, 0.0f, 710) == 0);
  assert(step(s, kR3, def, -0.8f, 0.0f, 720) == 1);
  assert(step(s, 0, def, -0.8f, 0.0f, 730) == 0);

  PadState p;
  assert(step(p, kR3, def, 0.9f, 0.0f, 0) == 0);
  assert(step(p, kR3, def, 0.9f, 0.0f, 100) == 0);
  assert(step(p, kR3, def, 0.0f, 0.0f, 200) == 0);
  assert(step(p, kR3, def, 0.9f, 0.0f, 300) == 1);

  PadState m;
  assert(step(m, kR3, def, 0, 0, 0) == 0);
  assert(step(m, 0, def, 0, 0, 80) == 0);
  assert(step(m, kR3, def, 0, 0, 150) == 0);
  char ev = 0;
  assert(step(m, 0, def, 0, 0, 230, &ev) == 1 && ev == 'M');

  Controls lr;
  lr.modifier_mask = kL1 | kR1;
  lr.axis = Axis::Dpad;
  PadState d;
  assert(step(d, kL1, lr, 0, 0, 0) == 0);
  assert(step(d, kL1 | kR1, lr, 0, 0, 10) == 0);
  assert(step(d, kL1 | kR1 | kDown, lr, 0, 0, 20) == 1);
  assert(step(d, kL1 | kR1, lr, 0, 0, 30) == 0);
  assert(step(d, kL1 | kR1 | kUp, lr, 0, 0, 40, &ev) == 1 && ev == 'D');
  assert(step(d, kL1 | kR1, lr, 0, 0, 50) == 0);
  assert(step(d, kL1 | kR1 | kDown, lr, 0, 0, 60, &ev) == 1 && ev == 'U');
  PadState lm;
  assert(step(lm, kL1 | kR1, lr, 0, 0, 0) == 0);
  assert(step(lm, 0, lr, 0, 0, 80) == 0);
  assert(step(lm, kL1 | kR1, lr, 0, 0, 150) == 0);
  assert(step(lm, 0, lr, 0, 0, 230, &ev) == 1 && ev == 'M');

  Controls l1left;
  l1left.modifier_mask = kL1;
  l1left.axis = Axis::LeftY;
  PadState ll;
  assert(step(ll, kL1, l1left, 0.9f, 0.0f, 0) == 0);
  assert(step(ll, kL1, l1left, 0.0f, -0.9f, 10, &ev) == 1 && ev == 'D');

  Controls tp;
  tp.modifier_mask = kTouchPad;
  tp.axis = Axis::LeftY;
  PadState t;
  assert(step(t, kL3, tp, 0, 0.9f, 0) == 0);
  assert(step(t, kTouchPad, tp, 0, 0.0f, 10) == 0);
  assert(step(t, kTouchPad, tp, 0, 0.9f, 20) == 1);

  // arbitrary chord: Options + L2 with right stick; double tap the chord
  Controls custom;
  custom.modifier_mask = kOptions | kL2;
  custom.axis = Axis::RightY;
  PadState c;
  assert(step(c, kOptions, custom, 0, 0, 0) == 0);
  assert(step(c, kOptions | kL2, custom, 0, 0, 10) == 0);
  assert(step(c, kOptions, custom, 0, 0, 20) ==
         0); // partial release = chord release
  assert(step(c, kOptions | kL2, custom, 0, 0, 100) == 0);
  assert(step(c, 0, custom, 0, 0, 180, &ev) == 1 && ev == 'M');

  PadState i;
  assert(step(i, kR3 | kIntercepted, def, 0.9f, 0, 0) == 0);
  assert(step(i, kR3, def, 0.9f, 0, 10) == 0);

  printf("pad logic tests passed\n");
  return 0;
}
