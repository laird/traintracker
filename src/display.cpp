#include "display.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <qrcode.h>  // ESP-IDF's QR encoder (esp_qrcode_generate), part of the Arduino core
#include <string.h>

#include "config.h"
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

// Half-width of the visible area at row y (the whole width on rectangular screens).
int halfWidthAt(int y) {
  int W = g().width(), H = g().height();
  if (!kRound) return W / 2;
  float r = W / 2.0f, dy = fabsf(y - H / 2.0f);
  return dy >= r ? 0 : (int)sqrtf(r * r - dy * dy);
}

// Visible width for a text line whose ink spans rows y-h/2 .. y+h/2.
// (Ink heights: font 2 ~ 14 px, font 4 ~ 22 px, of 16 / 26 px boxes.)
int widthFor(int y, int h) {
  int top = halfWidthAt(y - h / 2), bottom = halfWidthAt(y + h / 2);
  return 2 * (top < bottom ? top : bottom) - 2;
}

// Copy s into buf, shortened with ".." until it fits in maxW pixels.
void shorten(const char* s, char* buf, size_t cap, int font, int maxW) {
  strncpy(buf, s, cap - 1);
  buf[cap - 1] = 0;
  size_t len = strlen(buf);
  while (len > 2 && g().textWidth(buf, font) > maxW) {
    buf[--len] = 0;
    buf[len - 2] = buf[len - 1] = '.';
  }
}

// Draw s at (x, y) with the current datum in `font`, falling back to font 2
// and then shortening it so it fits in maxW.
void drawFit(const char* s, int x, int y, int font, int maxW) {
  if (font != 2 && g().textWidth(s, font) > maxW) font = 2;
  char buf[64];
  shorten(s, buf, sizeof buf, font, maxW);
  g().drawString(buf, x, y, font);
}

void fmtClock(time_t t, char* out, size_t cap, bool ampm) {
  struct tm lt;
  localtime_r(&t, &lt);
  int h = lt.tm_hour % 12;
  if (h == 0) h = 12;
  if (ampm) snprintf(out, cap, "%d:%02d %s", h, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM");
  else snprintf(out, cap, "%d:%02d", h, lt.tm_min);
}

const char* termName(const Departure& d, bool shortName) {
  if (d.term >= numStations()) return "?";
  StationInfo s = stationAt(d.term);
  return shortName ? s.shortName : s.name;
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

// Late (>= 2 min) or replaced by a bus: worth a glance from across the room.
bool disrupted(const Departure& t) { return t.live && (t.late() || t.bus()); }
const uint16_t kAmber = 0xFDE0;  // RGB(255, 190, 0): not one of the band colors

// ------------------------------------------------------------- main screen

void drawRoundBoard(const BoardView& v, uint16_t bg, uint16_t fg, int whole) {
  TFT_eSPI& d = g();
  const Departure& t = v.trains[0];
  const int W = d.width(), cx = W / 2;
  char buf[48], clock[16];

  if (disrupted(t)) {
    // Amber ring, 6 px, around the edge.
    d.fillScreen(kAmber);
    d.fillCircle(cx, cx, cx - 7, bg);
  } else {
    d.fillScreen(bg);
  }
  d.setTextColor(fg, bg);
  d.setTextDatum(MC_DATUM);

  // Clock (and track, once announced), with the data source as a mark to its
  // left: filled dot = live, ring = timetable, cross = no Wi-Fi.
  fmtClock(v.now, clock, sizeof clock, false);
  if (t.live && t.track[0]) snprintf(buf, sizeof buf, "%s  Trk %s", clock, t.track);
  else snprintf(buf, sizeof buf, "%s", clock);
  d.drawString(buf, cx + 5, 22, 2);
  int mx = cx + 5 - d.textWidth(buf, 2) / 2 - 8, my = 23;
  if (!v.wifiOk) {
    d.drawLine(mx - 3, my - 3, mx + 3, my + 3, fg);
    d.drawLine(mx - 3, my + 3, mx + 3, my - 3, fg);
  } else if (v.live) {
    d.fillCircle(mx, my, 3, fg);
  } else {
    d.drawCircle(mx, my, 3, fg);
  }

  // Minutes (font 8: digits only, ink rows 33..102), or h:mm (font 7) when far off.
  if (whole < 100) snprintf(buf, sizeof buf, "%d", whole);
  else snprintf(buf, sizeof buf, "%d:%02d", whole / 60, whole % 60);
  d.drawString(buf, cx, 66, whole < 100 ? 8 : 7);

  drawFit(urgencyShortMessage(whole, v.settings->bands), cx, 118, 4, widthFor(118, 22));

  // Departure time (already the delayed time for live trains) and either the
  // last stop or what's wrong.
  fmtClock((time_t)t.dep, clock, sizeof clock, false);
  if (t.live && t.bus()) snprintf(buf, sizeof buf, "%s BUS", clock);
  else if (t.live && t.late()) snprintf(buf, sizeof buf, "%s +%d late", clock, t.lateMinutes());
  else snprintf(buf, sizeof buf, "%s %s", clock, termName(t, true));
  drawFit(buf, cx, 138, 2, widthFor(138, 14));
}

void drawRectBoard(const BoardView& v, uint16_t bg, uint16_t fg, int whole) {
  TFT_eSPI& d = g();
  const Departure& t = v.trains[0];
  const int W = d.width(), H = d.height();
  const bool small = H < 200;
  char buf[64], t1[16], t2[16];
  StationInfo here = stationAt(stationIndex(v.settings->query.originStop));

  d.fillScreen(bg);
  if (disrupted(t))
    for (int i = 0; i < 4; i++) d.drawRect(i, i, W - 2 * i, H - 2 * i, kAmber);
  d.setTextColor(fg, bg);

  // Header: where and which way, and the time.
  snprintf(buf, sizeof buf, "%s %s", small ? here.shortName : here.name,
           v.settings->query.inbound ? "to NYC" : "from NYC");
  fmtClock(v.now, t1, sizeof t1, true);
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
  drawFit(urgencyMessage(whole, v.settings->bands), W / 2, small ? 86 : 162, 4, W - 8);

  // Departure and where the train goes.
  fmtClock((time_t)t.dep, t1, sizeof t1, true);
  fmtClock((time_t)t.arr, t2, sizeof t2, false);
  if (t.live && t.bus()) snprintf(buf, sizeof buf, "Bus replaces the %s train", t1);
  else if (t.live && t.late())
    snprintf(buf, sizeof buf, small ? "Leaves %s, %d min late" : "Leaves %s  -  %d min late", t1, t.lateMinutes());
  else snprintf(buf, sizeof buf, small ? "Leaves %s, %s %s" : "Leaves %s  -  %s %s", t1, termName(t, small), t2);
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
  if (t.live && t.track[0]) snprintf(buf, sizeof buf, "Trk %s  %s", t.track, src);
  else snprintf(buf, sizeof buf, "%s", src);
  d.setTextDatum(MR_DATUM);
  d.drawString(buf, W - 6, fy, 2);
}

}  // namespace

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
  if (!haveCanvas) tft.fillScreen(TFT_BLACK);
#else
  tft.setRotation(1);  // landscape
#endif
}

void displayMessage(const char* title, const char* detail) {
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
  if (v.count == 0) {
    displayMessage("No trains", "None in the timetable");
    return;
  }
  // Whole minutes drive both the number and the color, so they always agree.
  int whole = (int)((v.trains[0].dep - v.now) / 60);
  Rgb bg = urgencyColor(whole, v.settings->bands);
  uint16_t bg565 = toRgb565(bg), fg565 = toRgb565(textColorFor(bg));
  if (kRound) drawRoundBoard(v, bg565, fg565, whole);
  else drawRectBoard(v, bg565, fg565, whole);
  present();
  setLed(bg);
}

void displayQr(const char* qrText, const char* caption, const char* const* lines, int n) {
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
