#include "urgency.h"

namespace {
const Rgb kRed = {210, 20, 20};
const Rgb kGreen = {0, 190, 70};
const Rgb kBlueNear = {20, 110, 235};  // just past green
const Rgb kBlueFar = {40, 40, 150};    // 30+ minutes past green

uint8_t lerp(uint8_t a, uint8_t b, float t) { return (uint8_t)(a + (b - a) * t + 0.5f); }
}  // namespace

Rgb urgencyColor(int minutes, const Bands& b) {
  if (minutes <= b.red) return kRed;
  if (minutes <= b.green) return kGreen;
  float t = (minutes - b.green - 1) / 30.0f;
  if (t > 1) t = 1;
  return {lerp(kBlueNear.r, kBlueFar.r, t), lerp(kBlueNear.g, kBlueFar.g, t), lerp(kBlueNear.b, kBlueFar.b, t)};
}

Rgb textColorFor(Rgb bg) {
  // Perceived luminance (ITU-R BT.601).
  int y = (299 * bg.r + 587 * bg.g + 114 * bg.b) / 1000;
  return y > 150 ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
}

const char* urgencyMessage(int minutes, const Bands& b) {
  if (minutes <= b.red) return "Run for it!";
  if (minutes <= b.green) return "Leave now";
  if (minutes <= b.green + 5) return "Get ready";
  return "Relax";
}

const char* urgencyShortMessage(int minutes, const Bands& b) {
  if (minutes <= b.red) return "Run!";
  if (minutes <= b.green) return "Leave now";
  if (minutes <= b.green + 5) return "Get ready";
  return "Relax";
}
