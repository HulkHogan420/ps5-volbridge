/* Controller gestures for the PS5 volume bridge.
 *
 * Pure input logic (no PS5/Mono dependencies) so it can be host-tested.
 * Watches the read-only GamePad state the system UI already polls:
 *   hold the configured modifier button/chord, push the selected axis
 *   up/down -> 'U' / 'D' (one step per push; auto-repeat while held; the axis
 *   must be centred when the modifier is pressed so pressing it while already
 *   aiming does not change volume)
 *   double-tap the modifier without moving the axis -> 'M' (mute toggle)
 * The inputs still reach the game; this watcher does not consume them.
 *
 * Protocol note: the tokens 'U' / 'D' mean positive / negative selected axis
 * Y (or D-pad Down / Up). Verified on the console: positive stick Y is DOWN,
 * so the host worker maps 'D' (negative Y, up) to volume-up and 'U'
 * (positive Y, down) to volume-down.
 */
#pragma once

#include <cstdint>

#include "button_table.hpp"

namespace ps5vol {

inline constexpr float kTiltOn = 0.65f;
inline constexpr float kTiltOff = 0.35f;
inline constexpr int64_t kRepeatDelayMs = 400;
inline constexpr int64_t kRepeatEveryMs = 150;
inline constexpr int64_t kTapMaxMs = 300;
inline constexpr int64_t kDoubleTapMs = 350;

enum class Axis : uint8_t { RightY, LeftY, Dpad };

struct Controls {
  uint32_t modifier_mask = kR3;
  Axis axis = Axis::RightY;
};

/* Selected volume axis in "positive = down, negative = up" convention. */
inline float axis_y(const Controls &c, uint32_t buttons, float right_y,
                    float left_y) {
  switch (c.axis) {
  case Axis::LeftY:
    return left_y;
  case Axis::Dpad: {
    const bool up = (buttons & kUp) != 0;
    const bool down = (buttons & kDown) != 0;
    if (down && !up) return 1.0f;
    if (up && !down) return -1.0f;
    return 0.0f;
  }
  case Axis::RightY:
  default:
    return right_y;
  }
}

struct PadState {
  bool mod_prev = false;
  bool mod_armed = false;  /* axis was centred when the modifier went down */
  bool mod_tilted = false; /* a volume event fired during this hold */
  int8_t dir_latch = 0;    /* 0 none, +1 positive Y (down), -1 negative (up) */
  int64_t mod_down_ms = 0;
  int64_t next_repeat_ms = 0;
  int clicks = 0; /* quick modifier taps without tilt */
  int64_t last_release_ms = 0;
};

inline bool near_centre(float y) {
  return y <= kTiltOff && y >= -kTiltOff;
}

/* True when pad_update() would read the timestamp for this input. When false
 * the timestamp has no effect on events or state, so the hot GamePad.GetData
 * hook can skip clock_gettime() and pass any placeholder value. */
inline bool pad_update_needs_time(const PadState &s, uint32_t buttons,
                                  const Controls &controls, float right_y,
                                  float left_y) {
  if (buttons & kIntercepted) return false;
  if (s.clicks > 0) return true;

  const uint32_t mask =
      controls.modifier_mask != 0 ? controls.modifier_mask : kR3;
  const bool mod_down = (buttons & mask) == mask;
  if (mod_down != s.mod_prev) return true;
  if (!mod_down) return false;

  const float y = axis_y(controls, buttons, right_y, left_y);
  const bool armed = s.mod_armed || near_centre(y);
  if (!armed) return false;

  int8_t want = 0;
  if (y >= kTiltOn)
    want = 1;
  else if (y <= -kTiltOn)
    want = -1;
  else if (s.dir_latch == 1 && y > kTiltOff)
    want = 1;
  else if (s.dir_latch == -1 && y < -kTiltOff)
    want = -1;
  if (want == 0) return false;
  if (want != s.dir_latch) return true;
  return s.next_repeat_ms != 0;
}

/* Feed one GamePad.GetData result. Returns the number of events written to
 * out (at most 1 currently). Events are 'U', 'D' or 'M'. */
inline int pad_update(PadState &s, uint32_t buttons, const Controls &controls,
                      float right_y, float left_y, int64_t now_ms,
                      char out[4]) {
  if (buttons & kIntercepted) {
    s.mod_prev = false;
    s.mod_armed = false;
    s.mod_tilted = false;
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
    s.clicks = 0;
    s.last_release_ms = 0;
    return 0;
  }

  if (s.clicks > 0 && now_ms - s.last_release_ms > kDoubleTapMs) s.clicks = 0;

  const uint32_t mask =
      controls.modifier_mask != 0 ? controls.modifier_mask : kR3;
  const bool mod_down = (buttons & mask) == mask;
  const float y = axis_y(controls, buttons, right_y, left_y);
  int n = 0;

  if (mod_down && !s.mod_prev) {
    /* Press edge. Only arm if the axis is centred so that pressing the
     * modifier during normal aiming/play does not change the volume. */
    s.mod_down_ms = now_ms;
    s.mod_tilted = false;
    s.mod_armed = near_centre(y);
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
  } else if (!mod_down && s.mod_prev) {
    /* Release edge: a quick, untilted tap counts towards a double-tap. */
    const int64_t held_ms = now_ms - s.mod_down_ms;
    if (!s.mod_tilted && held_ms <= kTapMaxMs) {
      if (s.clicks == 1 && now_ms - s.last_release_ms <= kDoubleTapMs) {
        out[n++] = 'M';
        s.clicks = 0;
      } else {
        s.clicks = 1;
        s.last_release_ms = now_ms;
      }
    } else {
      s.clicks = 0;
    }
    s.mod_armed = false;
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
  } else if (mod_down) {
    if (!s.mod_armed && near_centre(y)) s.mod_armed = true;

    if (s.mod_armed) {
      int8_t want = 0;
      if (y >= kTiltOn)
        want = 1;
      else if (y <= -kTiltOn)
        want = -1;
      else if (s.dir_latch == 1 && y > kTiltOff)
        want = 1;
      else if (s.dir_latch == -1 && y < -kTiltOff)
        want = -1;

      if (want == 0) {
        s.dir_latch = 0;
        s.next_repeat_ms = 0;
      } else if (want != s.dir_latch) {
        s.dir_latch = want;
        s.mod_tilted = true;
        out[n++] = want > 0 ? 'U' : 'D';
        s.next_repeat_ms = now_ms + kRepeatDelayMs;
      } else if (s.next_repeat_ms != 0 && now_ms >= s.next_repeat_ms) {
        s.mod_tilted = true;
        out[n++] = want > 0 ? 'U' : 'D';
        s.next_repeat_ms = now_ms + kRepeatEveryMs;
      }
    }
  }

  s.mod_prev = mod_down;
  return n;
}

} // namespace ps5vol
