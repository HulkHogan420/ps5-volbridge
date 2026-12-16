/* Controller gestures for the PS5 volume bridge.
 *
 * Pure input logic (no PS5/Mono dependencies) so it can be host-tested.
 * Watches the read-only GamePad state the system UI already polls:
 *   hold a modifier (default R3), push the selected axis up/down -> 'U' / 'D'
 *     (one step per push; auto-repeat while held; the axis must be centred
 *      when the modifier is pressed so clicking it while already aiming does
 *      not change volume)
 *   double-tap the modifier without moving the axis -> 'M' (mute toggle)
 * The inputs still reach the game; this watcher does not consume them.
 *
 * Protocol note: the tokens 'U' / 'D' mean positive / negative
 * GamePadData.AnalogRightY (or the selected axis). Verified on the console:
 * positive Y is stick-DOWN, so the host worker maps 'D' (negative Y, up) to
 * volume-up and 'U' (positive Y, down) to volume-down.
 */
#pragma once

#include <cstdint>

namespace ps5vol {

inline constexpr uint32_t kUp = 2U;
inline constexpr uint32_t kDown = 8U;
inline constexpr uint32_t kL1 = 1024U;
inline constexpr uint32_t kR1 = 2048U;
inline constexpr uint32_t kL3 = 16384U;
inline constexpr uint32_t kR3 = 32768U;
inline constexpr uint32_t kTouchPad = 262144U;
inline constexpr uint32_t kIntercepted = 0x80000000U;

inline constexpr float kTiltOn = 0.65f;
inline constexpr float kTiltOff = 0.35f;
inline constexpr int64_t kRepeatDelayMs = 400;
inline constexpr int64_t kRepeatEveryMs = 150;
inline constexpr int64_t kTapMaxMs = 300;
inline constexpr int64_t kDoubleTapMs = 350;

enum class Modifier : uint8_t { R3, L3, L1, R1, L1R1, Touchpad };
enum class Axis : uint8_t { RightY, LeftY, Dpad };

struct Controls {
  Modifier modifier = Modifier::R3;
  Axis axis = Axis::RightY;
};

inline uint32_t modifier_mask(Modifier m) {
  switch (m) {
  case Modifier::R3:
    return kR3;
  case Modifier::L3:
    return kL3;
  case Modifier::L1:
    return kL1;
  case Modifier::R1:
    return kR1;
  case Modifier::L1R1:
    return kL1 | kR1;
  case Modifier::Touchpad:
    return kTouchPad;
  }
  return kR3;
}

/* Selected volume axis in "positive = down, negative = up" convention. */
inline float axis_y(const Controls &c, uint32_t buttons, float right_y,
                    float left_y) {
  switch (c.axis) {
  case Axis::LeftY:
    return left_y;
  case Axis::Dpad: {
    const bool up = (buttons & kUp) != 0;
    const bool down = (buttons & kDown) != 0;
    if (down && !up)
      return 1.0f;
    if (up && !down)
      return -1.0f;
    return 0.0f;
  }
  case Axis::RightY:
  default:
    return right_y;
  }
}

struct PadState {
  bool mod_prev = false;
  bool mod_armed = false;   /* axis was centred when the modifier went down */
  bool mod_tilted = false;  /* a volume event fired during this hold */
  int8_t dir_latch = 0;     /* 0 none, +1 positive Y (down), -1 negative (up) */
  int64_t mod_down_ms = 0;
  int64_t next_repeat_ms = 0;
  int clicks = 0;           /* quick modifier taps without tilt */
  int64_t last_release_ms = 0;
};

inline bool near_centre(float y) {
  return y <= kTiltOff && y >= -kTiltOff;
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

  if (s.clicks > 0 && now_ms - s.last_release_ms > kDoubleTapMs)
    s.clicks = 0;

  const uint32_t mask = modifier_mask(controls.modifier);
  const bool mod_down = (buttons & mask) == mask;
  const float y = axis_y(controls, buttons, right_y, left_y);
  int n = 0;

  if (mod_down && !s.mod_prev) {
    /* Press edge. Only arm if the axis is centred so that clicking the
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
    if (!s.mod_armed && near_centre(y))
      s.mod_armed = true;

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
