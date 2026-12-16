/* Shared controller button table and modifier-chord helpers.
 *
 * Single source of truth for the watcher, the settings server and the
 * settings page's generated JavaScript button table.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ps5vol {

/* GamePadButtons bits from Sce.PlayStation.Core.Input.GamePad.GetData. */
inline constexpr uint32_t kLeft = 1U;
inline constexpr uint32_t kUp = 2U;
inline constexpr uint32_t kRight = 4U;
inline constexpr uint32_t kDown = 8U;
inline constexpr uint32_t kSquare = 16U;
inline constexpr uint32_t kTriangle = 32U;
inline constexpr uint32_t kCircle = 64U;
inline constexpr uint32_t kCross = 128U;
inline constexpr uint32_t kOptions = 256U;
inline constexpr uint32_t kCreate = 512U;
inline constexpr uint32_t kL1 = 1024U;
inline constexpr uint32_t kR1 = 2048U;
inline constexpr uint32_t kL2 = 4096U;
inline constexpr uint32_t kR2 = 8192U;
inline constexpr uint32_t kL3 = 16384U;
inline constexpr uint32_t kR3 = 32768U;
inline constexpr uint32_t kTouchPad = 262144U;
inline constexpr uint32_t kIntercepted = 0x80000000U;

struct ButtonDef {
  const char *id;
  const char *label;
  uint32_t bit;
};

/* Canonical order, also used for canonical modifier strings and the page's
 * JavaScript table. */
inline constexpr ButtonDef kButtons[] = {
    {"l1", "L1", kL1},
    {"r1", "R1", kR1},
    {"l2", "L2", kL2},
    {"r2", "R2", kR2},
    {"l3", "L3", kL3},
    {"r3", "R3", kR3},
    {"touchpad", "Touchpad", kTouchPad},
    {"options", "Options", kOptions},
    {"create", "Create", kCreate},
    {"up", "D-pad Up", kUp},
    {"down", "D-pad Down", kDown},
    {"left", "D-pad Left", kLeft},
    {"right", "D-pad Right", kRight},
    {"triangle", "Triangle", kTriangle},
    {"circle", "Circle", kCircle},
    {"cross", "Cross", kCross},
    {"square", "Square", kSquare},
};

inline constexpr size_t kButtonCount = sizeof(kButtons) / sizeof(kButtons[0]);

inline constexpr uint32_t kSupportedMask =
    kLeft | kUp | kRight | kDown | kSquare | kTriangle | kCircle | kCross |
    kOptions | kCreate | kL1 | kR1 | kL2 | kR2 | kL3 | kR3 | kTouchPad;

inline int find_button_index(const std::string &id) {
  for (size_t i = 0; i < kButtonCount; ++i) {
    if (id == kButtons[i].id)
      return static_cast<int>(i);
  }
  return -1;
}

inline std::string trim_button_text(const std::string &in) {
  size_t a = 0;
  while (a < in.size() && (in[a] == ' ' || in[a] == '\t' || in[a] == '\r' ||
                           in[a] == '\n'))
    ++a;
  size_t b = in.size();
  while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' ||
                   in[b - 1] == '\r' || in[b - 1] == '\n'))
    --b;
  return in.substr(a, b - a);
}

/* Parses 1-4 button ids separated by '+'. Legacy whole values l1_r1 / l1r1 /
 * touch_pad are accepted. Returns the canonical string (ids in kButtons
 * order), or "" when invalid. */
inline std::string canonical_modifier(const std::string &raw) {
  std::string s = trim_button_text(raw);
  if (s == "l1_r1" || s == "l1r1")
    s = "l1+r1";
  else if (s == "touch_pad")
    s = "touchpad";
  if (s.empty())
    return "";

  uint32_t mask = 0;
  int count = 0;
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t plus = s.find('+', pos);
    if (plus == std::string::npos)
      plus = s.size();
    const std::string token = trim_button_text(s.substr(pos, plus - pos));
    if (!token.empty()) {
      const int idx = find_button_index(token);
      if (idx < 0)
        return "";
      const uint32_t bit = kButtons[idx].bit;
      if ((mask & bit) == 0) {
        mask |= bit;
        if (++count > 4)
          return "";
      }
    }
    if (plus == s.size())
      break;
    pos = plus + 1;
  }
  if (mask == 0)
    return "";

  std::string out;
  for (size_t i = 0; i < kButtonCount; ++i) {
    if (mask & kButtons[i].bit) {
      if (!out.empty())
        out += "+";
      out += kButtons[i].id;
    }
  }
  return out;
}

/* True when a D-pad up/down modifier can never arm on a D-pad volume axis
 * (pressing the modifier itself tilts that axis). */
inline bool modifier_conflicts_with_axis(const std::string &raw_modifier,
                                         const std::string &axis) {
  if (axis != "dpad")
    return false;
  const std::string canon = canonical_modifier(raw_modifier);
  if (canon.empty())
    return false;
  size_t pos = 0;
  while (pos <= canon.size()) {
    size_t plus = canon.find('+', pos);
    if (plus == std::string::npos)
      plus = canon.size();
    const std::string token = canon.substr(pos, plus - pos);
    if (token == "up" || token == "down")
      return true;
    if (plus == canon.size())
      break;
    pos = plus + 1;
  }
  return false;
}

/* Canonical modifier string -> button mask. */
inline bool modifier_mask(const std::string &raw, uint32_t &out) {
  const std::string canon = canonical_modifier(raw);
  if (canon.empty())
    return false;
  uint32_t mask = 0;
  size_t pos = 0;
  while (pos <= canon.size()) {
    size_t plus = canon.find('+', pos);
    if (plus == std::string::npos)
      plus = canon.size();
    const int idx = find_button_index(canon.substr(pos, plus - pos));
    if (idx < 0 || (kButtons[idx].bit & ~kSupportedMask) != 0)
      return false;
    mask |= kButtons[idx].bit;
    if (plus == canon.size())
      break;
    pos = plus + 1;
  }
  if (mask == 0)
    return false;
  out = mask;
  return true;
}

} // namespace ps5vol
