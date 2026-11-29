#include "urgency.h"

namespace {
const Rgb kRed = {210, 20, 20};
const Rgb kGreen = {0, 190, 70};
const Rgb kBlueNear = {20, 110, 235};  // just past green
const Rgb kBlueFar = {40, 40, 150};    // 30+ minutes past green

uint8_t lerp(uint8_t a, uint8_t b, float t) { return (uint8_t)(a + (b - a) * t + 0.5f); }

uint8_t clampMax(uint8_t v, uint8_t hi) { return v > hi ? hi : v; }
}  // namespace

void Timing::normalize() {
  leaveFrom = clampMax(leaveFrom, 90);
  if (leaveFrom < 1) leaveFrom = 1;
  leaveTo = clampMax(leaveTo, 120);
  if (leaveTo < leaveFrom) leaveTo = leaveFrom;
  if (tooLate > leaveFrom) tooLate = leaveFrom;  // never skip a train you could leave for in time
  getReady = clampMax(getReady, 180);
  if (getReady < leaveTo) getReady = leaveTo;
  lateRing = clampMax(lateRing, 60);
}

Rgb urgencyColor(int minutes, const Timing& t) {
  if (minutes < t.leaveFrom) return kRed;
  if (minutes <= t.leaveTo) return kGreen;
  float f = (minutes - t.leaveTo - 1) / 30.0f;
  if (f > 1) f = 1;
  return {lerp(kBlueNear.r, kBlueFar.r, f), lerp(kBlueNear.g, kBlueFar.g, f), lerp(kBlueNear.b, kBlueFar.b, f)};
}

Rgb textColorFor(Rgb bg) {
  // Perceived luminance (ITU-R BT.601).
  int y = (299 * bg.r + 587 * bg.g + 114 * bg.b) / 1000;
  return y > 150 ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
}

const char* urgencyMessage(int minutes, const Timing& t) {
  if (minutes < t.leaveFrom) return "Run for it!";
  if (minutes <= t.leaveTo) return "Leave now";
  if (minutes <= t.getReady) return "Get ready";
  return "Relax";
}

const char* urgencyShortMessage(int minutes, const Timing& t) {
  if (minutes < t.leaveFrom) return "Run!";
  if (minutes <= t.leaveTo) return "Leave now";
  if (minutes <= t.getReady) return "Get ready";
  return "Relax";
}
