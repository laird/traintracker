#pragma once
// Maps "whole minutes until the train leaves" (the number on screen) to a
// color and a short message, in three bands:
//
//   <= red     RED    you can't comfortably make it        (default 10)
//   <= green   GREEN  leave now: the right time to go      (default 11-15)
//   >  green   BLUE   wait; deeper blue the longer the wait
#include <stdint.h>

struct Rgb {
  uint8_t r, g, b;
};

struct Bands {
  uint8_t red = 10;    // at or below: red
  uint8_t green = 15;  // above red, at or below: green; above: blue
};

Rgb urgencyColor(int minutes, const Bands& b = Bands());

// Black or white, whichever reads better on `bg`.
Rgb textColorFor(Rgb bg);

// What to do now, for wide screens ("Run for it!") and in at most 9
// characters for small/round ones ("Run!").
const char* urgencyMessage(int minutes, const Bands& b = Bands());
const char* urgencyShortMessage(int minutes, const Bands& b = Bands());

// RGB888 -> RGB565 for TFT displays.
inline uint16_t toRgb565(Rgb c) {
  return (uint16_t)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
}
