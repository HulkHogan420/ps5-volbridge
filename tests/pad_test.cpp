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

  // Lazy clock: idle frames and no-op holds must not read the clock.
  int clock_calls = 0;
  auto lazy_step = [&](PadState &s, uint32_t buttons, const Controls &c,
                       float ry, float ly, int64_t time_ms, char *event) {
    char e[4] = {};
    const int n = pad_update_lazy(
        s, buttons, c, ry, ly,
        [&]() -> int64_t {
          ++clock_calls;
          return time_ms;
        },
        e);
    if (event && n) *event = e[0];
    return n;
  };

  PadState lazy;
  assert(lazy_step(lazy, 0, def, 0.0f, 0.0f, 0, nullptr) == 0);
  assert(clock_calls == 0);
  assert(lazy_step(lazy, kCross, def, 0.9f, 0.0f, 0, nullptr) == 0);
  assert(clock_calls == 0);
  assert(lazy_step(lazy, kR3, def, 0.0f, 0.0f, 10, nullptr) == 0);
  assert(clock_calls == 1); // press edge
  const int after_press = clock_calls;
  assert(lazy_step(lazy, kR3, def, 0.0f, 0.0f, 20, nullptr) == 0);
  assert(clock_calls == after_press);
  assert(lazy_step(lazy, kR3, def, 0.8f, 0.0f, 30, &ev) == 1 && ev == 'U');
  assert(clock_calls == after_press + 1);
  const int after_tilt = clock_calls;
  assert(lazy_step(lazy, kR3, def, 0.0f, 0.0f, 40, nullptr) == 0);
  assert(clock_calls == after_tilt); // clears latch without waiting on time
  assert(lazy_step(lazy, 0, def, 0.0f, 0.0f, 50, nullptr) == 0);
  assert(clock_calls == after_tilt + 1); // release edge

  PadState click_state;
  click_state.clicks = 1;
  clock_calls = 0;
  assert(lazy_step(click_state, 0, def, 0.0f, 0.0f, 0, nullptr) == 0);
  assert(clock_calls == 1);
  PadState intercepted_state;
  clock_calls = 0;
  assert(lazy_step(intercepted_state, kR3 | kIntercepted, def, 0.9f, 0.0f, 0,
                   nullptr) == 0);
  assert(clock_calls == 0);

  // Exhaustive lazy-clock check: at most one clock call per update; when the
  // clock is not called, arbitrary timestamps produce identical state/events;
  // the lazy update always matches the explicit-timestamp wrapper.
  auto same_state = [](const PadState &a, const PadState &b) {
    return a.mod_prev == b.mod_prev && a.mod_armed == b.mod_armed &&
           a.mod_tilted == b.mod_tilted && a.dir_latch == b.dir_latch &&
           a.mod_down_ms == b.mod_down_ms &&
           a.next_repeat_ms == b.next_repeat_ms && a.clicks == b.clicks &&
           a.last_release_ms == b.last_release_ms;
  };
  const uint32_t button_cases[] = {0,      kR3,       kR3 | kIntercepted,
                                   kCross, kL1 | kR1, kR3 | kUp};
  const float y_cases[] = {-1.0f, -0.5f, -0.2f, 0.0f, 0.2f, 0.5f, 1.0f};
  for (int mod_prev = 0; mod_prev < 2; ++mod_prev)
    for (int mod_armed = 0; mod_armed < 2; ++mod_armed)
      for (int mod_tilted = 0; mod_tilted < 2; ++mod_tilted)
        for (int latch_i = 0; latch_i < 3; ++latch_i)
          for (int repeat = 0; repeat < 2; ++repeat)
            for (int clicks = 0; clicks < 2; ++clicks)
              for (int release = 0; release < 2; ++release)
                for (const uint32_t buttons : button_cases)
                  for (const float ry : y_cases) {
                    PadState st{};
                    st.mod_prev = mod_prev != 0;
                    st.mod_armed = mod_armed != 0;
                    st.mod_tilted = mod_tilted != 0;
                    st.dir_latch = static_cast<int8_t>(latch_i - 1);
                    st.next_repeat_ms = repeat ? 100 : 0;
                    st.clicks = clicks;
                    st.last_release_ms = release ? -1000 : 0;

                    PadState lazy_state = st;
                    PadState zero_state = st;
                    PadState huge_state = st;
                    PadState expected_state = st;
                    char lazy_ev[4] = {};
                    char zero_ev[4] = {};
                    char huge_ev[4] = {};
                    char expected_ev[4] = {};
                    int calls = 0;
                    const int nl = pad_update_lazy(
                        lazy_state, buttons, def, ry, 0.0f,
                        [&]() -> int64_t {
                          ++calls;
                          return 424242;
                        },
                        lazy_ev);
                    assert(calls <= 1);
                    const int nz = pad_update(zero_state, buttons, def, ry,
                                              0.0f, 0, zero_ev);
                    const int nh = pad_update(huge_state, buttons, def, ry,
                                              0.0f, 999999, huge_ev);
                    const int ne = pad_update(expected_state, buttons, def, ry,
                                              0.0f, 424242, expected_ev);
                    assert(nl == ne && same_state(lazy_state, expected_state));
                    for (int i = 0; i < nl; ++i)
                      assert(lazy_ev[i] == expected_ev[i]);
                    if (calls == 0) {
                      assert(nl == nz && nl == nh);
                      assert(same_state(lazy_state, zero_state));
                      assert(same_state(zero_state, huge_state));
                      for (int i = 0; i < nl; ++i)
                        assert(lazy_ev[i] == zero_ev[i] &&
                               zero_ev[i] == huge_ev[i]);
                    }
                  }

  printf("pad logic tests passed\n");
  return 0;
}
