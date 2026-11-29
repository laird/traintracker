#pragma once
// Maps "minutes until the train leaves" to a color and a short coaching
// message. `ideal` is the sweet spot (default 10 min: time to walk to the
// platform without waiting around), which is pure green.
//
//   too late  <-- red -- orange -- yellow -- GREEN -- teal -- blue -- indigo -->  lots of time
//               3      5        7.5       ideal    +5     +12    +25
#include <stdint.h>

struct Rgb {
  uint8_t r, g, b;
};

Rgb urgencyColor(float minutes, float ideal = 10.0f);

// Black or white, whichever reads better on `bg`.
Rgb textColorFor(Rgb bg);

// A few words telling you what to do right now.
const char* urgencyMessage(float minutes, float ideal = 10.0f);
// The same advice in at most 9 characters, for small/round screens.
const char* urgencyShortMessage(float minutes, float ideal = 10.0f);

// RGB888 -> RGB565 for TFT displays.
inline uint16_t toRgb565(Rgb c) {
  return (uint16_t)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
}
