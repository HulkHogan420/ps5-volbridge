/* Controller gestures for the PS5 volume bridge.
 *
 * Pure input logic (no PS5/Mono dependencies) so it can be host-tested.
 * Watches the read-only GamePad state the system UI already polls:
 *   hold R3 (right-stick click), push right stick up/down -> 'U' / 'D'
 *     (one step per push; auto-repeat while held; stick must be centred when
 *      R3 is pressed so clicking R3 while aiming does not change volume)
 *   double-tap R3 without tilting the stick -> 'M' (mute toggle)
 * The inputs still reach the game; this watcher does not consume them.
 *
 * Protocol note: the tokens 'U' / 'D' mean positive / negative
 * GamePadData.AnalogRightY. Verified on the console: positive Y is stick-DOWN,
 * so the host worker maps 'D' (negative Y, stick up) to volume-up and 'U'
 * (positive Y, stick down) to volume-down.
 */
#pragma once

#include <cstdint>

namespace ps5vol {

inline constexpr uint32_t kR3 = 32768U;
inline constexpr uint32_t kIntercepted = 0x80000000U;

inline constexpr float kTiltOn = 0.65f;
inline constexpr float kTiltOff = 0.35f;
inline constexpr int64_t kRepeatDelayMs = 400;
inline constexpr int64_t kRepeatEveryMs = 150;
inline constexpr int64_t kTapMaxMs = 300;
inline constexpr int64_t kDoubleTapMs = 350;

struct PadState {
  bool r3_prev = false;
  bool r3_armed = false;   // stick was centred when R3 went down
  bool r3_tilted = false;  // a volume event fired during this R3 hold
  int8_t dir_latch = 0;    // 0 none, +1 up, -1 down
  int64_t r3_down_ms = 0;
  int64_t next_repeat_ms = 0;
  int clicks = 0;          // quick R3 taps without tilt
  int64_t last_release_ms = 0;
};

inline bool near_centre(float y) {
  return y <= kTiltOff && y >= -kTiltOff;
}

/* Feed one GamePad.GetData result. Returns the number of events written to
 * out (at most 1 currently). Events are 'U', 'D' or 'M'. */
inline int pad_update(PadState &s, uint32_t buttons, float right_y,
                      int64_t now_ms, char out[4]) {
  if (buttons & kIntercepted) {
    s.r3_prev = false;
    s.r3_armed = false;
    s.r3_tilted = false;
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
    s.clicks = 0;
    s.last_release_ms = 0;
    return 0;
  }

  if (s.clicks > 0 && now_ms - s.last_release_ms > kDoubleTapMs)
    s.clicks = 0;

  const bool r3 = (buttons & kR3) != 0;
  int n = 0;

  if (r3 && !s.r3_prev) {
    /* Press edge. Only arm if the stick is centred so that clicking R3
     * during normal aiming does not change the volume. */
    s.r3_down_ms = now_ms;
    s.r3_tilted = false;
    s.r3_armed = near_centre(right_y);
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
  } else if (!r3 && s.r3_prev) {
    /* Release edge: a quick, untilted tap counts towards a double-tap. */
    const int64_t held_ms = now_ms - s.r3_down_ms;
    if (!s.r3_tilted && held_ms <= kTapMaxMs) {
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
    s.r3_armed = false;
    s.dir_latch = 0;
    s.next_repeat_ms = 0;
  } else if (r3) {
    if (!s.r3_armed && near_centre(right_y))
      s.r3_armed = true;

    if (s.r3_armed) {
      int8_t want = 0;
      if (right_y >= kTiltOn)
        want = 1;
      else if (right_y <= -kTiltOn)
        want = -1;
      else if (s.dir_latch == 1 && right_y > kTiltOff)
        want = 1;
      else if (s.dir_latch == -1 && right_y < -kTiltOff)
        want = -1;

      if (want == 0) {
        s.dir_latch = 0;
        s.next_repeat_ms = 0;
      } else if (want != s.dir_latch) {
        s.dir_latch = want;
        s.r3_tilted = true;
        out[n++] = want > 0 ? 'U' : 'D';
        s.next_repeat_ms = now_ms + kRepeatDelayMs;
      } else if (s.next_repeat_ms != 0 && now_ms >= s.next_repeat_ms) {
        s.r3_tilted = true;
        out[n++] = want > 0 ? 'U' : 'D';
        s.next_repeat_ms = now_ms + kRepeatEveryMs;
      }
    }
  }

  s.r3_prev = r3;
  return n;
}

} // namespace ps5vol
