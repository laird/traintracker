#include "urgency.h"

namespace {
struct Stop {
  float offset;  // minutes relative to ideal
  Rgb color;
};

// Absolute minutes for the "late" stops scale with ideal, so a 6-minute walk
// still gets red/orange/yellow before its green.
const Stop kStops[] = {
    {-0.70f, {200, 0, 0}},     // ideal 10 -> 3 min: you will probably miss it
    {-0.50f, {255, 60, 0}},    // 5 min: red-orange
    {-0.25f, {255, 200, 0}},   // 7.5 min: yellow
    {0.00f, {0, 210, 70}},     // ideal: green
    {0.50f, {0, 180, 170}},    // 15 min: teal
    {1.20f, {0, 100, 230}},    // 22 min: blue
    {2.50f, {60, 40, 150}},    // 35+ min: indigo
};
const int kNumStops = sizeof kStops / sizeof kStops[0];

uint8_t lerp(uint8_t a, uint8_t b, float t) { return (uint8_t)(a + (b - a) * t + 0.5f); }
}  // namespace

Rgb urgencyColor(float minutes, float ideal) {
  if (ideal <= 0) ideal = 10;
  float x = (minutes - ideal) / ideal;
  if (x <= kStops[0].offset) return kStops[0].color;
  for (int i = 1; i < kNumStops; i++) {
    if (x <= kStops[i].offset) {
      const Stop& a = kStops[i - 1];
      const Stop& b = kStops[i];
      float t = (x - a.offset) / (b.offset - a.offset);
      return {lerp(a.color.r, b.color.r, t), lerp(a.color.g, b.color.g, t), lerp(a.color.b, b.color.b, t)};
    }
  }
  return kStops[kNumStops - 1].color;
}

Rgb textColorFor(Rgb bg) {
  // Perceived luminance (ITU-R BT.601).
  int y = (299 * bg.r + 587 * bg.g + 114 * bg.b) / 1000;
  return y > 140 ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
}

const char* urgencyMessage(float minutes, float ideal) {
  if (ideal <= 0) ideal = 10;
  if (minutes < ideal * 0.5f) return "Run for it!";
  if (minutes < ideal - 1.5f) return "Hurry - go now!";
  if (minutes <= ideal + 1.5f) return "Perfect - leave now";
  if (minutes <= ideal + 5.0f) return "Get ready";
  return "Relax";
}

const char* urgencyShortMessage(float minutes, float ideal) {
  if (ideal <= 0) ideal = 10;
  if (minutes < ideal * 0.5f) return "Run!";
  if (minutes < ideal - 1.5f) return "Hurry!";
  if (minutes <= ideal + 1.5f) return "Leave now";
  if (minutes <= ideal + 5.0f) return "Get ready";
  return "Relax";
}
