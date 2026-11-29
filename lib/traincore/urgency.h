#pragma once
// Everything about "when should I leave?" -- all in minutes, all set by the
// user on the setup page. For the train shown, minutes until it leaves:
//
//   under tooLate            skipped: too late, the next train is shown
//   tooLate .. leaveFrom-1   RED    "Run!" (and the next train is offered)
//   leaveFrom .. leaveTo     GREEN  "Leave now" ("Go now" on the round screen)  <- the best time to go
//   leaveTo+1 .. getReady    BLUE   "Get ready" ("Ready")
//   above getReady           deeper BLUE  "Relax"
//
// A train running lateRing or more minutes behind schedule gets a yellow rim and a delay alert.
#include <stdint.h>

struct Timing {
  uint8_t tooLate = 5;     // skip trains leaving sooner than this
  uint8_t leaveFrom = 11;  // best time to leave: from ...
  uint8_t leaveTo = 15;    // ... to this many minutes before the train
  uint8_t getReady = 20;   // "Get ready" up to here, "Relax" beyond
  uint8_t lateRing = 2;    // yellow rim + delay alert when this many minutes late (0 = never)

  // Put the values in order (too late <= leave from <= leave to <= get ready).
  void normalize();
};

struct Rgb {
  uint8_t r, g, b;
};

Rgb urgencyColor(int minutes, const Timing& t = Timing());

// Black or white, whichever reads better on `bg`.
Rgb textColorFor(Rgb bg);

// What to do now, for wide screens ("Run for it!") and in at most 9
// characters for small/round ones ("Run!").
const char* urgencyMessage(int minutes, const Timing& t = Timing());
const char* urgencyShortMessage(int minutes, const Timing& t = Timing());

// Red: catchable only if you hurry.
inline bool isRed(int minutes, const Timing& t) { return minutes < t.leaveFrom; }

// RGB888 -> RGB565 for TFT displays.
inline uint16_t toRgb565(Rgb c) {
  return (uint16_t)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
}
