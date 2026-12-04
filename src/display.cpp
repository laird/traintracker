#include "display.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <qrcode.h>  // ESP-IDF's QR encoder (esp_qrcode_generate), part of the Arduino core
#include <string.h>
#include <strings.h>

#include "config.h"
#include "fontpack.h"
#include "network.h"

namespace {

TFT_eSPI tft;

#ifdef BOARD_C3_ROUND
// Draw each frame off-screen (160x160x16 bit = 50 KB) and push it in one go:
// no flicker, and the round panel needs only one full-screen write.
TFT_eSprite canvas(&tft);
bool haveCanvas = false;
TFT_eSPI& g() { return haveCanvas ? (TFT_eSPI&)canvas : tft; }
void present() {
  if (haveCanvas) canvas.pushSprite(0, 0);
}
const bool kRound = true;

// GC9D01 init sequence for this panel, from Waveshare's ESP32-C3-LCD-0.71 demo:
// {command, data length, data...}.
const uint8_t kGc9d01Init[] = {
    0xFE, 0, 0xEF, 0,
    0x80, 1, 0xFF, 0x81, 1, 0xFF, 0x82, 1, 0xFF, 0x83, 1, 0xFF,
    0x84, 1, 0xFF, 0x85, 1, 0xFF, 0x86, 1, 0xFF, 0x87, 1, 0xFF,
    0x88, 1, 0xFF, 0x89, 1, 0xFF, 0x8A, 1, 0xFF, 0x8B, 1, 0xFF,
    0x8C, 1, 0xFF, 0x8D, 1, 0xFF, 0x8E, 1, 0xFF, 0x8F, 1, 0xFF,
    0x3A, 1, 0x05,  // 16-bit color
    0xEC, 1, 0x01,
    0x74, 7, 0x02, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x98, 1, 0x3E, 0x99, 1, 0x3E,
    0xB5, 2, 0x0D, 0x0D,
    0x60, 4, 0x38, 0x0F, 0x79, 0x67,
    0x61, 4, 0x38, 0x11, 0x79, 0x67,
    0x64, 6, 0x38, 0x17, 0x71, 0x5F, 0x79, 0x67,
    0x65, 6, 0x38, 0x13, 0x71, 0x5B, 0x79, 0x67,
    0x6A, 2, 0x00, 0x00,
    0x6C, 7, 0x22, 0x02, 0x22, 0x02, 0x22, 0x22, 0x50,
    0x6E, 32, 0x03, 0x03, 0x01, 0x01, 0x00, 0x00, 0x0F, 0x0F, 0x0D, 0x0D, 0x0B, 0x0B, 0x09, 0x09, 0x00, 0x00,
              0x00, 0x00, 0x0A, 0x0A, 0x0C, 0x0C, 0x0E, 0x0E, 0x10, 0x10, 0x00, 0x00, 0x02, 0x02, 0x04, 0x04,
    0xBF, 1, 0x01,
    0xF9, 1, 0x40,
    0x9B, 1, 0x3B,
    0x93, 3, 0x33, 0x7F, 0x00,
    0x7E, 1, 0x30,
    0x70, 6, 0x0D, 0x02, 0x08, 0x0D, 0x02, 0x08,
    0x71, 3, 0x0D, 0x02, 0x08,
    0x91, 2, 0x0E, 0x09,
    0xC3, 1, 0x19, 0xC4, 1, 0x19, 0xC9, 1, 0x3C,
    0xF0, 6, 0x53, 0x15, 0x0A, 0x04, 0x00, 0x3E,
    0xF2, 6, 0x53, 0x15, 0x0A, 0x04, 0x00, 0x3A,
    0xF1, 6, 0x56, 0xA8, 0x7F, 0x33, 0x34, 0x5F,
    0xF3, 6, 0x52, 0xA4, 0x7F, 0x33, 0x34, 0xDF,
    0x36, 1, GC9D01_MADCTL,
};

void initGc9d01() {
  // TFT_eSPI::init() has set up SPI and sent its GC9A01 sequence. Hard-reset
  // the panel to clear that, then configure it as a GC9D01.
  digitalWrite(TFT_RST, LOW);
  delay(10);
  digitalWrite(TFT_RST, HIGH);
  delay(120);
  for (size_t i = 0; i < sizeof kGc9d01Init;) {
    tft.writecommand(kGc9d01Init[i++]);
    uint8_t n = kGc9d01Init[i++];
    while (n--) tft.writedata(kGc9d01Init[i++]);
  }
  tft.writecommand(0x11);  // sleep out
  delay(200);
  tft.writecommand(0x29);  // display on
  delay(20);
}
#else
TFT_eSPI& g() { return tft; }
void present() {}
const bool kRound = false;
#endif

void setLed(Rgb c) {
#ifdef LED_R_PIN
  auto out = [](int pin, uint8_t v) {
    int level = v * LED_BRIGHTNESS / 255;
#ifdef LED_ACTIVE_LOW
    level = 255 - level;
#endif
    analogWrite(pin, level);
  };
  out(LED_R_PIN, c.r);
  out(LED_G_PIN, c.g);
  out(LED_B_PIN, c.b);
#else
  (void)c;
#endif
}

int gEdgeInset = 0;  // keep text inside the yellow ring when it is drawn

// Half-width of the visible area at row y (the whole width on rectangular screens).
int halfWidthAt(int y) {
  int W = g().width(), H = g().height();
  if (!kRound) return W / 2 - gEdgeInset;
  float r = W / 2.0f - gEdgeInset, dy = fabsf(y - H / 2.0f);
  return dy >= r ? 0 : (int)sqrtf(r * r - dy * dy);
}

// Visible width for a text line whose ink spans rows y-h/2 .. y+h/2.
// (Ink heights: font 2 ~ 14 px, font 4 ~ 22 px, of 16 / 26 px boxes.)
int widthFor(int y, int h) {
  int top = halfWidthAt(y - h / 2), bottom = halfWidthAt(y + h / 2);
  return 2 * (top < bottom ? top : bottom) - 2;
}

// ------------------------------------------------------------- scrolling text
// Text wider than its line scrolls slowly: shows the start for 1.5 s, slides
// left at ~25 px/s until the end is in view, pauses, and starts over.

struct Marquee {
  char text[96];
  int left, top, w, h, font, textW;
  uint16_t fg, bg;
  int lastOffset;
  int8_t rim;  // 0 = a straight line; kRimTop / kRimBottom = along the round screen's edge
  float from, to;  // rim: the arc it may use, in degrees (see drawRim)
};
void drawRimFrame(Marquee& m, int offset);
Marquee gMarquee[4];
int gNumMarquees = 0;
uint32_t gMarqueeStart = 0;
const int kPauseMs = 1500, kPxPerSec = 25;

int marqueeOffset(const Marquee& m, uint32_t now) {
  int travel = m.textW - m.w + 4;
  int scrollMs = travel * 1000 / kPxPerSec;
  uint32_t t = (now - gMarqueeStart) % (uint32_t)(kPauseMs + scrollMs + kPauseMs);
  if (t < (uint32_t)kPauseMs) return 0;
  if (t < (uint32_t)(kPauseMs + scrollMs)) return (int)((t - kPauseMs) * kPxPerSec / 1000);
  return travel;
}

void drawMarqueeFrame(Marquee& m, int offset) {
  if (m.rim) {
    drawRimFrame(m, offset);
    return;
  }
  TFT_eSPI& d = g();
  d.setViewport(m.left, m.top, m.w, m.h);  // clip to this line's strip
  d.fillRect(0, 0, m.w, m.h, m.bg);
  d.setTextColor(m.fg, m.bg);
  d.setTextDatum(ML_DATUM);
  d.drawString(m.text, -offset, m.h / 2, m.font);
  d.resetViewport();
  m.lastOffset = offset;
}

// A new screen: forget the old scrolling lines.
void resetMarquees() {
  gNumMarquees = 0;
  gMarqueeStart = millis();
}

// Draw s at (x, y) with the current datum and text colors in `font`, falling
// back to font 2; if it still doesn't fit in maxW, it scrolls.
void drawFit(const char* s, int x, int y, int font, int maxW) {
  TFT_eSPI& d = g();
  if (font != 2 && d.textWidth(s, font) > maxW) font = 2;
  int tw = d.textWidth(s, font);
  if (tw <= maxW || gNumMarquees == 4 || maxW <= 0) {
    d.drawString(s, x, y, font);
    return;
  }
  uint8_t datum = d.getTextDatum();
  int h = d.fontHeight(font);
  Marquee& m = gMarquee[gNumMarquees++];
  m.rim = 0;
  strncpy(m.text, s, sizeof m.text - 1);
  m.text[sizeof m.text - 1] = 0;
  m.font = font;
  m.textW = tw;
  m.w = maxW;
  m.h = h;
  m.left = (datum == MC_DATUM || datum == TC_DATUM || datum == BC_DATUM) ? x - maxW / 2
           : (datum == MR_DATUM || datum == TR_DATUM || datum == BR_DATUM) ? x - maxW
                                                                           : x;
  m.top = (datum == ML_DATUM || datum == MC_DATUM || datum == MR_DATUM) ? y - h / 2
          : (datum == BL_DATUM || datum == BC_DATUM || datum == BR_DATUM) ? y - h
                                                                          : y;
  m.fg = (uint16_t)d.textcolor;  // the colors the caller set
  m.bg = (uint16_t)d.textbgcolor;
  drawMarqueeFrame(m, 0);
  d.setTextDatum(datum);
}


// ------------------------------------------------------------- text around the rim
// Round screen: a line of text follows the edge, across the top (reading left
// to right, letters upright) or along the bottom (letters' tops toward the
// middle, like the writing on a coin). Each letter is drawn upright into a
// small sprite and rotated into place. Too long for its arc: it scrolls along it.

const int8_t kRimTop = 1, kRimBottom = 2;
const float kRimR = 71.5f;                  // radius of the letters' middle line
const int kRimInner = 63, kRimOuter = 81;   // the band they occupy
// Arcs, in degrees clockwise from 3 o'clock (y points down).
// The top line takes only the arc it needs, centered at 12 o'clock; the bottom
// line gets the rest of the circle (down one side, along the bottom and up the
// other), so long station names fit. Short text stays centered at 6 o'clock.
const float kRimGap = 7;  // degrees left empty between the two lines

const char kBadge = '\x02';  // stands for the line-color dot
uint32_t gBadgeColor = 0;   // Departure::kHasColor | 0xRRGGBB for the dot; 0 = none
const FontPack* gPack = nullptr;  // the city's fonts, or null: built-in fonts

#ifdef BOARD_C3_ROUND
// One letter, drawn upright white-on-black, then rotated onto the canvas.
const int kGlyph = 21;
TFT_eSprite gGlyph(&tft);
bool gGlyphOk = false;

float rimArcLen(const Marquee& m) { return kRimR * fabsf(m.to - m.from) * (float)M_PI / 180; }

// Bytes in the character at p: UTF-8 sequences with a city font (station
// names like "Saint-Lazare" or "King's Cross"), single bytes otherwise.
int charLen(const char* p) {
  uint8_t c = (uint8_t)*p;
  if (!gPack || c < 0xC0) return 1;
  int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
  for (int i = 1; i < n; i++)
    if (((uint8_t)p[i] & 0xC0) != 0x80) return 1;
  return n;
}

int glyphWidth(const char* p, int len) {
  if (*p == kBadge) return 15;
  char one[5] = {};
  memcpy(one, p, len);
  return gGlyph.textWidth(one, 2);  // the city font when loaded, else font 2
}
int rimTextWidth(const char* s) {
  int w = 0;
  for (int n; *s; s += n) w += glyphWidth(s, n = charLen(s));
  return w;
}

// Paint the band under an arc (from..to degrees, any order) in `color`.
void fillRimBand(float from, float to, uint16_t color) {
  TFT_eSPI& d = g();
  float a = from < to ? from : to, b = from < to ? to : from;
  // TFT_eSPI arcs: 0 degrees = 6 o'clock, clockwise.
  int s0 = (int)floorf(a - 90 - 2), s1 = (int)ceilf(b - 90 + 2);
  int cx = d.width() / 2;
  for (int x = s0; x < s1;) {  // split where it crosses 6 o'clock (0/360)
    int lo = ((x % 360) + 360) % 360, hi = lo + (s1 - x);
    if (hi > 360) hi = 360;
    d.drawArc(cx, cx, kRimOuter, kRimInner, lo, hi, color, color, false);
    x += hi - lo;
  }
}

// Brightness 0..63 of a white-on-black sprite pixel (stored byte-swapped).
inline int coverage(uint16_t swapped) { return (((swapped >> 8) | (swapped << 8)) >> 5) & 0x3F; }

// Put the upright letter in gGlyph (white on black; grey = partly covered)
// on the canvas, centered at (x, y), turned by `rad` clockwise and
// anti-aliased: each screen pixel averages 4x4 samples of the letter.
void stampRotated(int x, int y, float rad, uint16_t fg) {
  const uint16_t* px = (const uint16_t*)gGlyph.getPointer();
  float c = cosf(rad), s = sinf(rad), mid = kGlyph / 2.0f;
  for (int dy = -15; dy <= 15; dy++)
    for (int dx = -15; dx <= 15; dx++) {
      int sum = 0;
      for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++) {
          float ox = dx + (sx + 0.5f) / 4 - 0.5f, oy = dy + (sy + 0.5f) / 4 - 0.5f;
          int u = (int)floorf(mid + ox * c + oy * s), v = (int)floorf(mid - ox * s + oy * c);
          if (u >= 0 && u < kGlyph && v >= 0 && v < kGlyph) sum += coverage(px[v * kGlyph + u]);
        }
      if (!sum) continue;
      int X = x + dx, Y = y + dy;
      canvas.drawPixel(X, Y, sum == 16 * 63 ? fg : canvas.alphaBlend(sum * 255 / (16 * 63), fg, canvas.readPixel(X, Y)));
    }
}

uint16_t rgb565(uint32_t rgb) { return toRgb565({(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb}); }

void drawRimFrame(Marquee& m, int offset) {
  TFT_eSPI& d = g();
  bool top = m.rim == kRimTop;
  float from = m.from, to = m.to;
  fillRimBand(from, to, m.bg);
  float len = rimArcLen(m);
  // Short text is centered on its arc; long text starts at its beginning.
  float s = m.textW < len ? (len - m.textW) / 2 : -offset;
  int cx = d.width() / 2, half = kGlyph / 2;
  for (const char* p = m.text; *p;) {
    int n = charLen(p), w = glyphWidth(p, n);
    const char* ch = p;
    p += n;
    float mid = s + w / 2.0f;
    s += w;
    if (mid - w / 2.0f < -0.5f || mid + w / 2.0f > len + 0.5f || *ch == ' ') continue;  // whole letters only
    float deg = top ? from + mid / kRimR * 180 / (float)M_PI : from - mid / kRimR * 180 / (float)M_PI;
    float rad = deg * (float)M_PI / 180;
    int x = (int)lroundf(cx + kRimR * cosf(rad)), y = (int)lroundf(cx + kRimR * sinf(rad));
    if (*ch == kBadge) {  // round, so no rotation: the line's color, ringed in the text color
      d.fillSmoothCircle(x, y, 6, m.fg, m.bg);
      d.fillSmoothCircle(x, y, 5, rgb565(gBadgeColor), m.fg);
      continue;
    }
    gGlyph.fillSprite(TFT_BLACK);
    char one[5] = {};
    memcpy(one, ch, n);
    gGlyph.setTextColor(TFT_WHITE, TFT_BLACK);
    gGlyph.setTextDatum(MC_DATUM);
    gGlyph.drawString(one, half, half, 2);
    stampRotated(x, y, (top ? deg + 90 : deg - 90) * (float)M_PI / 180, m.fg);
  }
  m.lastOffset = offset;
}

// Draw `text` (the countdown) in the city's digit font, or built-in `font`,
// shrunk to at most maxW wide, centered at (x, y), smoothed: drawn full size
// off-screen white on black, then each screen pixel averages 4x4 samples.
void drawScaled(const char* text, int font, int x, int y, int maxW, uint16_t fg) {
  TFT_eSPI& d = g();
  TFT_eSprite src(&tft);
  src.setColorDepth(16);
  if (gPack) src.loadFont(gPack->font[kFontDigits]);
  int tw = src.textWidth(text, font), th = src.fontHeight(font);
  float k = tw > maxW ? (float)maxW / tw : 1.0f;
  if (!haveCanvas || !src.createSprite(tw, th)) {  // no memory: the 7-segment font fits as is
    src.unloadFont();
    d.drawString(text, x, y, 7);
    return;
  }
  src.fillSprite(TFT_BLACK);
  src.setTextColor(TFT_WHITE, TFT_BLACK);
  src.setTextDatum(TL_DATUM);
  src.drawString(text, 0, 0, font);
  const uint16_t* px = (const uint16_t*)src.getPointer();
  int dw = (int)ceilf(tw * k), dh = (int)ceilf(th * k), left = x - dw / 2, top = y - dh / 2;
  for (int dy = 0; dy < dh; dy++)
    for (int dx = 0; dx < dw; dx++) {
      int sum = 0;
      for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++) {
          int u = (int)((dx + (sx + 0.5f) / 4) / k), v = (int)((dy + (sy + 0.5f) / 4) / k);
          if (u < tw && v < th) sum += coverage(px[v * tw + u]);
        }
      if (!sum) continue;
      int X = left + dx, Y = top + dy;
      canvas.drawPixel(X, Y, sum == 16 * 63 ? fg : canvas.alphaBlend(sum * 255 / (16 * 63), fg, canvas.readPixel(X, Y)));
    }
  src.deleteSprite();
  src.unloadFont();
}

// Write `text` along the top (arc from..to, clockwise) or bottom (from..to,
// counterclockwise) edge, scrolling if it doesn't fit.
// Without the off-screen canvas, falls back to a straight line near that edge.
void drawRim(int8_t rim, const char* text, uint16_t fg, uint16_t bg, float from, float to) {
  TFT_eSPI& d = g();
  if (!haveCanvas || !gGlyphOk) {
    String flat = text;
    flat.replace(String(kBadge), "");
    d.setTextColor(fg, bg);
    d.setTextDatum(MC_DATUM);
    int y = rim == kRimTop ? 22 : 140;
    drawFit(flat.c_str(), d.width() / 2, y, 2, widthFor(y, 14));
    return;
  }
  Marquee tmp;
  Marquee& m = gNumMarquees < 4 ? gMarquee[gNumMarquees] : tmp;
  snprintf(m.text, sizeof m.text, "%s", text);
  m.rim = rim;
  m.from = from;
  m.to = to;
  m.font = 2;
  m.fg = fg;
  m.bg = bg;
  m.textW = rimTextWidth(m.text);
  m.w = (int)rimArcLen(m);
  if (m.textW > m.w && &m != &tmp) gNumMarquees++;  // scrolls
  drawRimFrame(m, 0);
}
// Draw with one of the city's fonts if there is one (else built-in `font`).
void drawCityText(const char* text, FontRole role, int font, int x, int y, uint16_t fg, uint16_t bg) {
  TFT_eSPI& d = g();
  if (gPack && haveCanvas) {
    d.loadFont(gPack->font[role]);
    d.setTextColor(fg);  // smooth fonts then blend with what's on the canvas (rim, yellow band)
  } else {
    d.setTextColor(fg, bg);
  }
  d.setTextDatum(MC_DATUM);
  d.drawString(text, x, y, font);
  if (gPack && haveCanvas) d.unloadFont();
}
int cityTextWidth(const char* text, FontRole role, int font) {
  TFT_eSPI& d = g();
  if (!gPack || !haveCanvas) return d.textWidth(text, font);
  d.loadFont(gPack->font[role]);
  int w = d.textWidth(text);
  d.unloadFont();
  return w;
}
#else
void drawCityText(const char* text, FontRole, int font, int x, int y, uint16_t fg, uint16_t bg) {
  g().setTextColor(fg, bg);
  g().setTextDatum(MC_DATUM);
  g().drawString(text, x, y, font);
}
int cityTextWidth(const char* text, FontRole, int font) { return g().textWidth(text, font); }
void drawRimFrame(Marquee&, int) {}
int rimTextWidth(const char* s) { return g().textWidth(s, 2); }
void drawScaled(const char* text, int, int x, int y, int, uint16_t) { g().drawString(text, x, y, 7); }
void drawRim(int8_t, const char*, uint16_t, uint16_t, float, float) {}
#endif

bool gClock24 = false;  // the city's habit: 16:05 (London) or 4:05 PM (New York)

// "9:22", "9:22 AM", "9:22 EST", "9:22 AM EDT"; or 24-hour "16:05 GMT".
void fmtClock(time_t t, char* out, size_t cap, bool ampm, bool zone = false) {
  struct tm lt;
  localtime_r(&t, &lt);
  if (gClock24) {
    char tz[8] = "";
    if (zone) strftime(tz, sizeof tz, " %Z", &lt);
    snprintf(out, cap, "%d:%02d%s", lt.tm_hour, lt.tm_min, tz);
    return;
  }
  int h = lt.tm_hour % 12;
  if (h == 0) h = 12;
  char tz[8] = "";
  if (zone) strftime(tz, sizeof tz, " %Z", &lt);  // EST/EDT, GMT/BST: the city's time zone
  if (ampm) snprintf(out, cap, "%d:%02d %s%s", h, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM", tz);
  else snprintf(out, cap, "%d:%02d%s", h, lt.tm_min, tz);
}

const char* destName(const Departure& d) { return d.dest[0] ? d.dest : "?"; }

// ------------------------------------------------------------- logo

const uint16_t kLogoNavy = 0x08C6;   // #0E1A30
const uint16_t kLogoRed = 0xD0A2;    // #D21414
const uint16_t kLogoGreen = 0x05E8;  // #00BE46
const uint16_t kLogoBlue = 0x137D;   // #146EEB
const uint16_t kLogoRail = 0x7C96;   // #7F93B5
const uint16_t kLogoLamp = 0xFE83;   // #FFD21F

// The round "Train Tracker" badge (same design as docs/logo.svg, which is in
// 160-unit coordinates), centered at (cx, cy) and scaled by s.
void drawLogo(TFT_eSPI& d, int cx, int cy, float s, uint16_t outside) {
  auto X = [&](float x) { return cx + (x - 80) * s; };
  auto Y = [&](float y) { return cy + (y - 80) * s; };
  d.fillSmoothCircle(cx, cy, (int)(80 * s), kLogoNavy, outside);
  // Countdown ring. TFT_eSPI arc angles: 0 = 6 o'clock, clockwise.
  int r = (int)(67 * s), ir = (int)(56 * s);
  d.drawSmoothArc(cx, cy, r, ir, 40, 140, kLogoRed, kLogoNavy, true);
  d.drawSmoothArc(cx, cy, r, ir, 155, 245, kLogoGreen, kLogoNavy, true);
  d.drawSmoothArc(cx, cy, r, ir, 260, 360, kLogoBlue, kLogoNavy, false);
  d.drawSmoothArc(cx, cy, r, ir, 0, 30, kLogoBlue, kLogoNavy, false);
  d.fillSmoothCircle((int)X(140.57f), (int)Y(69.32f), (int)(5.5f * s), kLogoBlue, kLogoNavy);  // round ends
  d.fillSmoothCircle((int)X(49.25f), (int)Y(133.26f), (int)(5.5f * s), kLogoBlue, kLogoNavy);
  // Train, seen from the front.
  d.fillSmoothRoundRect((int)X(55), (int)Y(40), (int)(50 * s), (int)(62 * s), (int)(13 * s), TFT_WHITE, kLogoNavy);
  d.fillSmoothRoundRect((int)X(61), (int)Y(48), (int)(38 * s), (int)(24 * s), (int)(6 * s), kLogoNavy, TFT_WHITE);
  d.fillSmoothRoundRect((int)X(70), (int)Y(42.5f), (int)(20 * s), (int)(3.5f * s) + 1, (int)(1.75f * s), kLogoNavy,
                        TFT_WHITE);
  d.fillSmoothCircle((int)X(66), (int)Y(89), (int)(5 * s), kLogoLamp, TFT_WHITE);
  d.fillSmoothCircle((int)X(94), (int)Y(89), (int)(5 * s), kLogoLamp, TFT_WHITE);
  d.fillSmoothRoundRect((int)X(75), (int)Y(86), (int)(10 * s), (int)(6 * s), (int)(2 * s), kLogoNavy, TFT_WHITE);
  // Track running toward you.
  d.drawWideLine(X(68), Y(110), X(92), Y(110), 3 * s, kLogoRail, kLogoNavy);
  d.drawWideLine(X(62), Y(121), X(98), Y(121), 3 * s, kLogoRail, kLogoNavy);
  d.drawWideLine(X(70), Y(102), X(59), Y(126), 4 * s, TFT_WHITE, kLogoNavy);
  d.drawWideLine(X(90), Y(102), X(101), Y(126), 4 * s, TFT_WHITE, kLogoNavy);
}

// ------------------------------------------------------------- QR code

struct QrJob {
  int x, y, size;  // top-left and exact size of the code in pixels (quiet zone not included)
} qrJob;

void drawQrModules(esp_qrcode_handle_t qr) {
  TFT_eSPI& d = g();
  int n = esp_qrcode_get_size(qr);
  // Module i spans [i*size/n, (i+1)*size/n): modules may differ by a pixel,
  // which scanners handle fine, and the code fills exactly `size` pixels.
  auto edge = [&](int i) { return i * qrJob.size / n; };
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (esp_qrcode_get_module(qr, x, y))
        d.fillRect(qrJob.x + edge(x), qrJob.y + edge(y), edge(x + 1) - edge(x), edge(y + 1) - edge(y), TFT_BLACK);
}

// Caller provides the white background (at least one module of margin).
void drawQr(const char* text, int x, int y, int size) {
  qrJob = {x, y, size};
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.display_func = drawQrModules;
  cfg.max_qrcode_version = 6;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;
  esp_qrcode_generate(&cfg, text);
}

// Late (by the user's threshold) or replaced by a bus: worth a glance from across the room.
bool isLate(const Departure& t, const Timing& tm) { return t.live && t.lateBy(tm.lateRing); }
bool disrupted(const Departure& t, const Timing& tm) { return isLate(t, tm) || (t.live && t.bus()); }
const uint16_t kYellow = 0xFEA0;  // RGB(255, 214, 0): not one of the band colors

// ------------------------------------------------------------- main screen

// Full name of where a train goes, when the timetable knows it.
const char* destLong(const BoardView& v, const Departure& t) {
  if (v.net && t.term < v.net->numStations) return v.net->stations[t.term].name;
  return destName(t);
}

// "16:02 Irvington to Grand Central 16:42": leaves, from, to, arrives.
void describeTrip(const BoardView& v, const Departure& t, const char* prefix, char* out, size_t cap) {
  char dep[16], arr[16] = "", route[12] = "";
  fmtClock((time_t)t.dep, dep, sizeof dep, false);
  if (t.arr > t.dep) {
    arr[0] = ' ';
    fmtClock((time_t)t.arr, arr + 1, sizeof arr - 1, false);
  }
  // A stop several routes serve: say which bus it is.
  if (t.routeLabel[0] && !v.settings->query.route[0]) snprintf(route, sizeof route, " %s", t.routeLabel);
  snprintf(out, cap, "%s%s %s%s to %s%s", prefix, dep, v.stationName, route, destLong(v, t), arr);
}

// The railroad's own word for the train at your station, when it's worth
// knowing in the last minutes: "boarding", "all aboard", "arriving", "at platform".
const char* boardingWords(const char* status) {
  if (!strcasecmp(status, "Now boarding") || !strcasecmp(status, "Boarding")) return "boarding";
  if (!strcasecmp(status, "All aboard")) return "all aboard";
  if (!strcasecmp(status, "Arriving") || !strcasecmp(status, "Approaching")) return "arriving";
  if (!strcasecmp(status, "Arrived")) return "at platform";
  return nullptr;
}

// The line's color: from the provider (online systems) or the timetable's line.
uint32_t lineColor(const BoardView& v, const Departure& t) {
  if (t.color) return t.color;
  if (v.net && t.line >= 0 && t.line < v.net->numLines) return Departure::kHasColor | v.net->lines[t.line].color;
  return 0;
}

// Round screen. Across the top edge: data source, clock, and the train's
// track or trouble. Middle: minutes and what to do. Along the bottom edge:
// the train, e.g. "16:02 Stoke Newington to Liverpool Street 16:27". A late
// train (or a replacement bus) turns the edge band yellow.
void drawRoundBoard(const BoardView& v, uint16_t bg, uint16_t fg, int whole) {
  TFT_eSPI& d = g();
  const Departure& t = v.trains[0];
  const int W = d.width(), cx = W / 2;
  char buf[96], clock[16];

  bool trouble = disrupted(t, v.settings->timing);
  uint16_t bandBg = trouble ? kYellow : bg, bandFg = trouble ? TFT_BLACK : fg;
  d.fillScreen(bg);
  if (trouble) d.fillSmoothCircle(cx, cx, cx - 1, kYellow, bg), d.fillSmoothCircle(cx, cx, kRimInner, bg, kYellow);
  gEdgeInset = W / 2 - kRimInner;  // the middle text stays inside the band
  d.setTextColor(fg, bg);
  d.setTextDatum(MC_DATUM);

  // Top: a dot in the line's color (when known), the clock with EST/EDT,
  // then what's worth knowing: the track once announced, what's wrong, or
  // that the times are only the timetable's.
  bool offerNext = isRed(whole, v.settings->timing) && v.count > 1;
  const Departure& shown = offerNext ? v.trains[1] : t;
  gBadgeColor = lineColor(v, shown);
  fmtClock(v.now, clock, sizeof clock, false, true);
  int n = snprintf(buf, sizeof buf, gBadgeColor ? "%c %s" : "%.0s%s", kBadge, clock);
  const char* status = t.live ? boardingWords(t.status) : nullptr;
  if (!v.wifiOk) snprintf(buf + n, sizeof buf - n, "  no Wi-Fi");
  else if (t.live && t.bus()) snprintf(buf + n, sizeof buf - n, "  BUS");
  else if (isLate(t, v.settings->timing)) snprintf(buf + n, sizeof buf - n, "  +%d late", t.lateMinutes());
  else if (t.live && t.track[0]) snprintf(buf + n, sizeof buf - n, "  %s %s%s%s", v.trackWord, t.track, status ? " " : "", status ? status : "");
  else if (status) snprintf(buf + n, sizeof buf - n, "  %s", status);
  else if (!v.live) snprintf(buf + n, sizeof buf - n, v.pastEnd ? "  old timetable" : "  timetable");
  // Its arc: just wide enough (at least 10 o'clock to 2), centered at 12.
  float half = rimTextWidth(buf) / kRimR * 90 / (float)M_PI + 2;
  if (half < 30) half = 30;
  if (half > 100) half = 100;
  drawRim(kRimTop, buf, bandFg, bandBg, 270 - half, 270 + half);

  // Minutes in the city's digits (or font 8), or h:mm shrunk to fit when far off.
  if (whole < 100) snprintf(buf, sizeof buf, "%d", whole);
  else snprintf(buf, sizeof buf, "%d:%02d", whole / 60, whole % 60);
  if (whole < 100) drawCityText(buf, kFontDigits, 8, cx, 60, fg, bg);
  else drawScaled(buf, 8, cx, 66, 100, fg);  // "2:15" is too wide at full size: shrink it, clear of the rim
  const char* msg = urgencyShortMessage(whole, v.settings->timing);
  if (gPack) drawCityText(msg, kFontText, 4, cx, 110, fg, bg);
  else drawFit(msg, cx, 110, 4, widthFor(110, 20));

  // Bottom: this train; when it's red ("only if you run") and another is
  // coming, the next one instead.
  describeTrip(v, shown, offerNext ? "Next " : "", buf, sizeof buf);
  // Everything else, reading from the upper left, down, along the bottom and up the right.
  drawRim(kRimBottom, buf, bandFg, bandBg, 270 - half - kRimGap, -90 + half + kRimGap);
}

void drawRectBoard(const BoardView& v, uint16_t bg, uint16_t fg, int whole) {
  TFT_eSPI& d = g();
  const Departure& t = v.trains[0];
  const int W = d.width(), H = d.height();
  const bool small = H < 200;
  char buf[64], t1[16], t2[16];

  d.fillScreen(bg);
  if (disrupted(t, v.settings->timing))
    for (int i = 0; i < 5; i++) d.drawRect(i, i, W - 2 * i, H - 2 * i, kYellow);
  d.setTextColor(fg, bg);

  // Header: where and which way, and the time.
  if (v.hubName[0])
    snprintf(buf, sizeof buf, "%s %s %s", v.stationName, v.settings->query.inbound ? "to" : "from", v.hubName);
  else
    snprintf(buf, sizeof buf, "%s", v.stationName);
  fmtClock(v.now, t1, sizeof t1, true, true);
  d.setTextDatum(MR_DATUM);
  d.drawString(t1, W - 6, 12, 2);
  d.setTextDatum(ML_DATUM);
  drawFit(buf, 6, 12, 2, W - d.textWidth(t1, 2) - 20);

  // Big countdown (font 7 has only digits and ':'), with a unit label.
  const char* unit = "min";
  if (whole < 100) {
    snprintf(buf, sizeof buf, "%d", whole);
  } else {
    snprintf(buf, sizeof buf, "%d:%02d", whole / 60, whole % 60);
    unit = "hr";
  }
  const int scale = small ? 1 : 2;
  d.setTextSize(scale);
  int numW = d.textWidth(buf, 7);
  d.setTextSize(1);
  int unitW = d.textWidth(unit, 4);
  int x0 = (W - numW - 8 - unitW) / 2;
  int cy = small ? 46 : 94;
  d.setTextDatum(ML_DATUM);
  d.setTextSize(scale);
  d.drawString(buf, x0, cy, 7);
  d.setTextSize(1);
  d.setTextDatum(BL_DATUM);
  d.drawString(unit, x0 + numW + 8, cy + (small ? 22 : 46), 4);

  // Coaching message.
  d.setTextDatum(MC_DATUM);
  drawFit(urgencyMessage(whole, v.settings->timing), W / 2, small ? 86 : 162, 4, W - 8);

  // Departure and where the train goes.
  fmtClock((time_t)t.dep, t1, sizeof t1, true);
  if (t.arr) fmtClock((time_t)t.arr, t2, sizeof t2, false);
  else t2[0] = 0;
  if (t.live && t.bus()) snprintf(buf, sizeof buf, "Bus replaces the %s train", t1);
  else if (isLate(t, v.settings->timing))
    snprintf(buf, sizeof buf, small ? "Leaves %s, %d min late" : "Leaves %s  -  %d min late", t1, t.lateMinutes());
  else snprintf(buf, sizeof buf, small ? "Leaves %s, %s %s" : "Leaves %s  -  %s %s", t1, destName(t), t2);
  drawFit(buf, W / 2, small ? 107 : 194, 2, W - 8);

  // Footer: the train after, and where the data came from.
  int fy = H - (small ? 9 : 14);
  if (!small) d.drawFastHLine(6, H - 28, W - 12, fg);
  d.setTextDatum(ML_DATUM);
  if (v.count > 1) {
    fmtClock((time_t)v.trains[1].dep, t1, sizeof t1, false);
    snprintf(buf, sizeof buf, "Then %s (%d min)", t1, (int)((v.trains[1].dep - v.now) / 60));
    d.drawString(buf, 6, fy, 2);
  }
  const char* src = !v.wifiOk ? "NO WIFI" : v.live ? "LIVE" : v.pastEnd ? "SCHED*" : "SCHED";
  const char* st = t.live ? boardingWords(t.status) : nullptr;
  if (t.live && t.track[0]) snprintf(buf, sizeof buf, "%s %s%s%s  %s", v.trackWord, t.track, st ? " " : "", st ? st : "", src);
  else if (st) snprintf(buf, sizeof buf, "%s  %s", st, src);
  else snprintf(buf, sizeof buf, "%s", src);
  d.setTextDatum(MR_DATUM);
  d.drawString(buf, W - 6, fy, 2);
}


// The alert that alternates with the board while the train is late or a bus
// replaces it: a warning sign and what's wrong, black on yellow, e.g.
//   /!\   5 min   delay   9:22 now 9:27
// Word-wrap text into up to maxLines lines, each at most widthFor(its row)
// wide in the rim font; the last line ends in "..." if the text doesn't fit.
// Drawn centered from y, lineH apart. Returns the lines used.
int drawWrapped(const char* text, int cx, int y, int lineH, int maxLines, uint16_t fg, uint16_t bg) {
  const char* p = text;
  int used = 0;
  for (int i = 0; i < maxLines && *p; i++) {
    while (*p == ' ') p++;
    int maxW = widthFor(y + i * lineH, 14);
    char line[64];
    size_t len = 0, fit = 0;
    // Grow word by word while it fits.
    while (true) {
      size_t next = len;
      while (p[next] == ' ') next++;
      while (p[next] && p[next] != ' ') next++;
      if (next >= sizeof line - 4) break;
      memcpy(line, p, next);
      line[next] = 0;
      if (cityTextWidth(line, kFontRim, 2) > maxW && fit) break;
      fit = len = next;
      if (!p[next]) break;
    }
    if (!fit) {  // a single word too long: cut it
      fit = strlen(p) < sizeof line - 4 ? strlen(p) : sizeof line - 4;
    }
    memcpy(line, p, fit);
    line[fit] = 0;
    p += fit;
    while (*p == ' ') p++;
    if (i == maxLines - 1 && *p) {  // more than fits: end with "..."
      while (strlen(line) && cityTextWidth((String(line) + "...").c_str(), kFontRim, 2) > maxW) {
        char* sp = strrchr(line, ' ');
        if (!sp) break;
        *sp = 0;
      }
      strncat(line, "...", sizeof line - strlen(line) - 1);
    }
    drawCityText(line, kFontRim, 2, cx, y + i * lineH, fg, bg);
    used++;
  }
  return used;
}

// The alert that alternates with the board, black on yellow with a warning
// sign, for the most important of: a cancelled train you might have taken;
// the next train being late or replaced by a bus; news about the line.
//   /!\   Cancelled  the 7:40  equipment availability
//   /!\   5 min  delay  9:22 now 9:27
//   /!\   Buses  Harlem line  Buses replace trains between Southeast and Wassaic
void drawAlert(const BoardView& v) {
  TFT_eSPI& d = g();
  const int W = d.width(), H = d.height(), cx = W / 2, y0 = (H - 135) / 2;
  d.fillScreen(kYellow);
  bool trainTrouble = v.count && disrupted(v.trains[0], v.settings->timing);
  if (!v.cancelled && !trainTrouble && v.note) {
    // News about the line: a small sign, then the system's own words over 4 lines.
    d.fillTriangle(cx, y0 + 2, cx - 13, y0 + 25, cx + 13, y0 + 25, TFT_BLACK);
    d.fillRect(cx - 1, y0 + 9, 3, 9, kYellow);
    d.fillRect(cx - 1, y0 + 20, 3, 3, kYellow);
    FontRole tr = cityTextWidth(v.note->title, kFontText, 4) <= widthFor(y0 + 42, 22) ? kFontText : kFontRim;
    drawCityText(v.note->title, tr, tr == kFontText ? 4 : 2, cx, y0 + 42, TFT_BLACK, kYellow);
    drawWrapped(v.note->line, cx, y0 + 63, 15, 1, TFT_BLACK, kYellow);
    drawWrapped(v.note->text, cx, y0 + 81, 15, 4, TFT_BLACK, kYellow);
    return;
  }
  // Warning sign: black triangle, yellow "!".
  d.fillTriangle(cx, y0 + 6, cx - 24, y0 + 47, cx + 24, y0 + 47, TFT_BLACK);
  drawCityText("!", kFontText, 4, cx, y0 + 34, kYellow, TFT_BLACK);

  char big[24], word[32], detail[128], sched[16], now[16];
  if (v.cancelled) {  // cancellations come first: the train you'd catch isn't coming
    char when[16];
    fmtClock((time_t)v.cancelled->dep, when, sizeof when, false);
    snprintf(big, sizeof big, "Cancelled");
    snprintf(word, sizeof word, "the %s", when);
    snprintf(detail, sizeof detail, "%s", v.cancelReason[0] ? v.cancelReason : destName(*v.cancelled));
  } else if (trainTrouble && v.trains[0].bus()) {
    const Departure& t = v.trains[0];
    fmtClock((time_t)t.dep, now, sizeof now, false);
    snprintf(big, sizeof big, "Bus");
    snprintf(word, sizeof word, "replaces train");
    snprintf(detail, sizeof detail, "the %s to %s", now, destName(t));
  } else if (trainTrouble) {
    const Departure& t = v.trains[0];
    fmtClock((time_t)t.dep, now, sizeof now, false);
    fmtClock((time_t)(t.dep - t.delaySec), sched, sizeof sched, false);
    snprintf(big, sizeof big, "%d min", t.lateMinutes());
    snprintf(word, sizeof word, "delay");
    snprintf(detail, sizeof detail, "%s now %s", sched, now);
  } else {
    return;
  }
  drawCityText(big, kFontText, 4, cx, y0 + 66, TFT_BLACK, kYellow);
  // A word too long for the big font gets the small one.
  if (cityTextWidth(word, kFontText, 4) < widthFor(y0 + 92, 22)) drawCityText(word, kFontText, 4, cx, y0 + 92, TFT_BLACK, kYellow);
  else drawWrapped(word, cx, y0 + 92, 15, 1, TFT_BLACK, kYellow);
  // The detail (a reason like "equipment availability") in one or two lines.
  drawWrapped(detail, cx, cityTextWidth(detail, kFontRim, 2) <= widthFor(y0 + 118, 14) ? y0 + 118 : y0 + 112, 16, 2,
              TFT_BLACK, kYellow);
}

}  // namespace

bool boardHasAlert(const BoardView& v) {
  return v.cancelled || v.note || (v.count > 0 && disrupted(v.trains[0], v.settings->timing));
}

void displaySetClock24(bool on) { gClock24 = on; }

void displaySetFonts(const FontPack* pack) {
#ifdef BOARD_C3_ROUND
  if (pack == gPack) return;
  gPack = pack;
  if (!gGlyphOk) return;
  gGlyph.unloadFont();
  if (pack) gGlyph.loadFont(pack->font[kFontRim]);  // stays loaded: every rim letter uses it
#else
  (void)pack;  // the rectangular screens keep their built-in fonts
#endif
}

void displayTick() {
  static uint32_t last = 0;
  if (!gNumMarquees || millis() - last < 40) return;
  last = millis();
  bool changed = false;
  for (int i = 0; i < gNumMarquees; i++) {
    int off = marqueeOffset(gMarquee[i], last);
    if (off != gMarquee[i].lastOffset) {
      drawMarqueeFrame(gMarquee[i], off);
      changed = true;
    }
  }
  if (changed) present();
}

void displayBegin() {
#ifdef LED_R_PIN
  pinMode(LED_R_PIN, OUTPUT);
  pinMode(LED_G_PIN, OUTPUT);
  pinMode(LED_B_PIN, OUTPUT);
  setLed({0, 0, 0});
#endif
  tft.init();
#ifdef BOARD_C3_ROUND
  initGc9d01();
  canvas.setColorDepth(16);
  haveCanvas = canvas.createSprite(tft.width(), tft.height()) != nullptr;
  gGlyph.setColorDepth(16);
  gGlyphOk = gGlyph.createSprite(kGlyph, kGlyph) != nullptr;  // one letter of the rim text
  if (!haveCanvas) tft.fillScreen(TFT_BLACK);
#else
  tft.setRotation(1);  // landscape
#endif
}

void displayLogo(const char* caption) {
  resetMarquees();
  gEdgeInset = 0;
  TFT_eSPI& d = g();
  d.fillScreen(TFT_BLACK);
  int W = d.width(), H = d.height();
  if (kRound) {
    drawLogo(d, W / 2, H / 2, W / 160.0f, TFT_BLACK);
  } else {
    int size = (H < 200 ? H - 6 : H - 50);
    drawLogo(d, W / 2, size / 2 + 3, size / 160.0f, TFT_BLACK);
    if (caption && H >= 200) {
      d.setTextDatum(MC_DATUM);
      d.setTextColor(TFT_WHITE, TFT_BLACK);
      d.drawString(caption, W / 2, H - 22, 4);
    }
  }
  present();
  setLed({0, 0, 0});
}

void displayMessage(const char* title, const char* detail) {
  resetMarquees();
  gEdgeInset = 0;
  TFT_eSPI& d = g();
  g().fillScreen(TFT_BLACK);
  int W = d.width(), H = d.height();
  d.setTextDatum(MC_DATUM);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  drawFit(title, W / 2, H / 2 - 14, 4, widthFor(H / 2 - 14, 22));
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  drawFit(detail, W / 2, H / 2 + 16, 2, widthFor(H / 2 + 16, 14));
  present();
  setLed({0, 0, 0});
}

void displayInfo(const char* const* lines, int n) {
  resetMarquees();
  gEdgeInset = 0;
  TFT_eSPI& d = g();
  g().fillScreen(TFT_BLACK);
  int W = d.width(), H = d.height();
  const int lineH = 20;
  int y = H / 2 - (n - 1) * lineH / 2;
  d.setTextDatum(MC_DATUM);
  for (int i = 0; i < n; i++, y += lineH) {
    d.setTextColor(i == 0 ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);
    drawFit(lines[i], W / 2, y, 2, widthFor(y, 14));
  }
  present();
}

void displayBoard(const BoardView& v) {
  resetMarquees();
  gEdgeInset = 0;
  if (v.count == 0) {
    if (v.alert && (v.cancelled || v.note)) {  // no train left, but news: say it, in turn
      drawAlert(v);
      present();
      return;
    }
    displayMessage("No trains", v.emptyDetail);
    return;
  }
  // Whole minutes drive both the number and the color, so they always agree.
  int whole = (int)((v.trains[0].dep - v.now) / 60);
  Rgb bg = urgencyColor(whole, v.settings->timing);
  uint16_t bg565 = toRgb565(bg), fg565 = toRgb565(textColorFor(bg));
  if (v.alert && boardHasAlert(v)) drawAlert(v);  // (also for a cancellation when no train is left)
  else if (kRound) drawRoundBoard(v, bg565, fg565, whole);
  else drawRectBoard(v, bg565, fg565, whole);
  present();
  setLed(bg);
}

void displayQr(const char* qrText, const char* caption, const char* const* lines, int n) {
  resetMarquees();
  gEdgeInset = 0;
  TFT_eSPI& d = g();
  int W = d.width(), H = d.height();
  d.setTextDatum(MC_DATUM);
  if (kRound) {
    // White disc; 96 px code centered at y=71 (corners 5 px inside the
    // circle), caption in font 4 below with a 6 px gap.
    g().fillScreen(TFT_WHITE);
    drawQr(qrText, W / 2 - 48, 71 - 48, 96);
    d.setTextColor(TFT_BLACK, TFT_WHITE);
    drawFit(caption, W / 2, 137, 4, widthFor(137, 24));
  } else {
    // As big as the screen allows, on a white square with a quiet zone.
    g().fillScreen(TFT_BLACK);
    int q = H - 4 < W / 2 ? H - 4 : W / 2;
    d.fillRect(2, (H - q) / 2, q, q, TFT_WHITE);
    int margin = q / 14;
    drawQr(qrText, 2 + margin, (H - q) / 2 + margin, q - 2 * margin);
    int tx = q + 10, tw = W - tx - 4;
    d.setTextDatum(TL_DATUM);
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    int y = H / 2 - (n + 1) * 11;
    d.drawString(caption, tx, y, d.textWidth(caption, 4) <= tw ? 4 : 2);
    y += 30;
    d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    for (int i = 0; i < n; i++, y += 20) drawFit(lines[i], tx, y, 2, tw);
  }
  present();
  setLed({0, 0, 0});
}

void displayQrAlert(const char* qrText, const char* title, const char* const* lines, int n) {
  resetMarquees();
  gEdgeInset = 0;
  TFT_eSPI& d = g();
  int W = d.width(), H = d.height(), cx = W / 2;
  if (kRound) {
    // Yellow alert ring; inside, white with the code and what's wrong.
    d.fillScreen(kYellow);
    d.fillSmoothCircle(cx, cx, cx - 8, TFT_WHITE, kYellow);
    drawQr(qrText, cx - 44, 70 - 44, 88);
    FontRole r = cityTextWidth(title, kFontText, 4) <= widthFor(129, 22) - 16 ? kFontText : kFontRim;
    drawCityText(title, r, r == kFontText ? 4 : 2, cx, 129, TFT_BLACK, TFT_WHITE);
  } else {
    // As displayQr, framed in yellow.
    d.fillScreen(TFT_BLACK);
    for (int i = 0; i < 4; i++) d.drawRect(i, i, W - 2 * i, H - 2 * i, kYellow);
    int q = H - 12 < W / 2 ? H - 12 : W / 2;
    d.fillRect(6, (H - q) / 2, q, q, TFT_WHITE);
    int margin = q / 14;
    drawQr(qrText, 6 + margin, (H - q) / 2 + margin, q - 2 * margin);
    int tx = q + 14, tw = W - tx - 8;
    d.setTextDatum(TL_DATUM);
    d.setTextColor(kYellow, TFT_BLACK);
    int y = H / 2 - (n + 1) * 11;
    d.drawString(title, tx, y, d.textWidth(title, 4) <= tw ? 4 : 2);
    y += 30;
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    for (int i = 0; i < n; i++, y += 20) drawFit(lines[i], tx, y, 2, tw);
  }
  present();
}
