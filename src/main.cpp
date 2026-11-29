// Next Metro-North train from Irvington to Grand Central, color-coded by how
// long you have until it leaves (green = IDEAL_MINUTES, the right time to go).
//
// Data: the MTA's public GTFS-realtime feed, every FETCH_INTERVAL_S seconds,
// with the built-in timetable (lib/traincore/schedule_data.h) as a fallback
// and for trains beyond the live feed's horizon.
#include <Arduino.h>
#include <HTTPClient.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <sys/time.h>
#include <time.h>

#include "certs.h"
#include "config.h"
#include "gtfs_rt.h"
#include "schedule.h"
#include "urgency.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and set your Wi-Fi name and password."
#endif

namespace {

TFT_eSPI tft;

const int kLiveCap = 12;
Departure gLive[kLiveCap];
int gLiveCount = 0;
time_t gLiveAt = 0;              // wall-clock time of the last good fetch
uint32_t gLastFetchMs = 0;
bool gFetchedOnce = false;
char gLiveError[40] = "";

bool timeValid() { return time(nullptr) > 1700000000; }

// ---------------------------------------------------------------- live feed

// Buffered byte reader over the HTTP stream with an inactivity timeout.
class StreamSource : public ByteSource {
 public:
  StreamSource(WiFiClient& s, uint32_t timeoutMs) : s_(s), timeoutMs_(timeoutMs) {}
  int read() override {
    if (pos_ < len_) return buf_[pos_++];
    uint32_t start = millis();
    while (!s_.available()) {
      if (!s_.connected() || millis() - start > timeoutMs_) return -1;
      delay(2);
    }
    int got = s_.read(buf_, sizeof buf_);
    if (got <= 0) return -1;
    len_ = got;
    pos_ = 1;
    return buf_[0];
  }

 private:
  WiFiClient& s_;
  uint32_t timeoutMs_;
  uint8_t buf_[1024];
  int len_ = 0, pos_ = 0;
};

void fetchLive() {
  gFetchedOnce = true;
  WiFiClientSecure client;
  client.setCACert(kMtaRootCAs);
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding: the body is the raw protobuf
  http.setTimeout(15000);
  http.setUserAgent("traintracker-esp32/1.0");
  if (!http.begin(client, FEED_URL)) {
    snprintf(gLiveError, sizeof gLiveError, "bad URL");
    return;
  }
  uint32_t t0 = millis();
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    snprintf(gLiveError, sizeof gLiveError, code < 0 ? "net %d" : "HTTP %d", code);
    Serial.printf("feed: %s (%s)\n", gLiveError, http.errorToString(code).c_str());
    http.end();
    return;
  }

  int len = http.getSize();
  StreamSource src(*http.getStreamPtr(), 10000);
  Departure fresh[kLiveCap];
  int n = 0;
  int64_t notBefore = timeValid() ? (int64_t)time(nullptr) - 60 : 0;
  GtfsRtResult r = parseGtfsRt(src, len > 0 ? (uint32_t)len : 0, ORIGIN_STOP_ID, DEST_STOP_ID, notBefore,
                               fresh, &n, kLiveCap);
  http.end();

  Serial.printf("feed: %d bytes in %lu ms, %d trips, %d to dest, %d upcoming%s%s\n", len,
                (unsigned long)(millis() - t0), r.tripsSeen, r.matched, n, r.ok ? "" : ", error: ",
                r.ok ? "" : r.error);
  if (!r.ok) {
    snprintf(gLiveError, sizeof gLiveError, "feed %s", r.error ? r.error : "?");
    return;
  }

  // No NTP yet? The feed's own timestamp is good to a few seconds.
  if (!timeValid() && r.feedTimestamp) {
    struct timeval tv = {(time_t)r.feedTimestamp, 0};
    settimeofday(&tv, nullptr);
    gLastFetchMs = millis() - FETCH_INTERVAL_S * 1000UL;  // refetch now with the right cutoff
    return;
  }

  memcpy(gLive, fresh, sizeof fresh);
  gLiveCount = n;
  gLiveAt = time(nullptr);
  gLiveError[0] = 0;
}

// ---------------------------------------------------------------- choosing trains

struct Board {
  Departure trains[3];
  int count = 0;
  bool live = false;      // first train comes from live data
  bool pastEnd = false;   // timetable is out of date
};

Board buildBoard(time_t now) {
  Board b;
  time_t cutoff = now + MIN_MINUTES * 60;
  bool liveFresh = gLiveCount > 0 && now - gLiveAt <= LIVE_MAX_AGE_S;
  time_t schedFrom = cutoff;
  if (liveFresh) {
    for (int i = 0; i < gLiveCount; i++)
      if (gLive[i].dep >= cutoff) insertSorted(b.trains, &b.count, 3, gLive[i]);
    // The timetable only fills in past the live feed's horizon, so canceled
    // trains (absent from the live feed) are not resurrected.
    time_t horizon = (time_t)gLive[gLiveCount - 1].dep + 60;
    if (horizon > schedFrom) schedFrom = horizon;
  }
  b.pastEnd = addScheduled(schedFrom, b.trains, &b.count, 3).pastEnd;
  b.live = b.count > 0 && b.trains[0].live;
  return b;
}

// ---------------------------------------------------------------- drawing

void fmtClock(time_t t, char* out, size_t cap, bool ampm) {
  struct tm lt;
  localtime_r(&t, &lt);
  int h = lt.tm_hour % 12;
  if (h == 0) h = 12;
  if (ampm) snprintf(out, cap, "%d:%02d %s", h, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM");
  else snprintf(out, cap, "%d:%02d", h, lt.tm_min);
}

// Draws with `font`, falling back to font 2 if it would not fit in maxW.
void drawFit(const char* s, int x, int y, int font, int maxW) {
  if (tft.textWidth(s, font) > maxW) font = 2;
  tft.drawString(s, x, y, font);
}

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

void drawMessage(const char* title, const char* detail) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  drawFit(title, tft.width() / 2, tft.height() / 2 - 14, 4, tft.width() - 8);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  drawFit(detail, tft.width() / 2, tft.height() / 2 + 16, 2, tft.width() - 8);
  setLed({0, 0, 0});
}

void drawBoard(const Board& b, time_t now) {
  const int W = tft.width(), H = tft.height();
  const bool small = H < 200;
  char buf[48], t1[16], t2[16];

  if (b.count == 0) {
    drawMessage("No trains found", "Check the timetable data");
    return;
  }
  const Departure& d = b.trains[0];
  float minutes = (float)(d.dep - now) / 60.0f;
  int whole = (int)((d.dep - now) / 60);

  Rgb bg = urgencyColor(minutes, IDEAL_MINUTES);
  Rgb fg = textColorFor(bg);
  uint16_t bg565 = toRgb565(bg), fg565 = toRgb565(fg);
  tft.fillScreen(bg565);
  tft.setTextColor(fg565, bg565);
  setLed(bg);

  // Header: route and current time.
  tft.setTextDatum(TL_DATUM);
  tft.drawString(small ? "Irvington > GCT" : "Irvington > Grand Central", 6, 4, 2);
  fmtClock(now, t1, sizeof t1, true);
  tft.setTextDatum(TR_DATUM);
  tft.drawString(t1, W - 6, 4, 2);

  // Big countdown (font 7 has only digits and ':'), with a unit label.
  const char* unit = "min";
  if (whole < 100) {
    snprintf(buf, sizeof buf, "%d", whole);
  } else {
    snprintf(buf, sizeof buf, "%d:%02d", whole / 60, whole % 60);
    unit = "hr";
  }
  const int scale = small ? 1 : 2;
  tft.setTextSize(scale);
  int numW = tft.textWidth(buf, 7);
  tft.setTextSize(1);
  int unitW = tft.textWidth(unit, 4);
  int x0 = (W - numW - 8 - unitW) / 2;
  int cy = small ? 46 : 94;
  tft.setTextDatum(ML_DATUM);
  tft.setTextSize(scale);
  tft.drawString(buf, x0, cy, 7);
  tft.setTextSize(1);
  tft.setTextDatum(BL_DATUM);
  tft.drawString(unit, x0 + numW + 8, cy + (small ? 22 : 46), 4);

  // Coaching message.
  tft.setTextDatum(MC_DATUM);
  drawFit(urgencyMessage(minutes, IDEAL_MINUTES), W / 2, small ? 86 : 162, 4, W - 8);

  // Departure and arrival.
  fmtClock((time_t)d.dep, t1, sizeof t1, true);
  fmtClock((time_t)d.arr, t2, sizeof t2, false);
  snprintf(buf, sizeof buf, small ? "Leaves %s, GCT %s" : "Leaves %s  -  arrives GCT %s", t1, t2);
  drawFit(buf, W / 2, small ? 107 : 194, 2, W - 8);

  // Footer: the train after, and where the data came from.
  int fy = H - (small ? 9 : 14);
  if (!small) tft.drawFastHLine(6, H - 28, W - 12, fg565);
  tft.setTextDatum(ML_DATUM);
  if (b.count > 1) {
    fmtClock((time_t)b.trains[1].dep, t1, sizeof t1, false);
    snprintf(buf, sizeof buf, "Then %s (%d min)", t1, (int)((b.trains[1].dep - now) / 60));
    tft.drawString(buf, 6, fy, 2);
  }
  const char* src;
  if (b.live) src = "LIVE";
  else if (WiFi.status() != WL_CONNECTED) src = "NO WIFI";
  else if (b.pastEnd) src = "SCHED*";
  else src = "SCHED";
  tft.setTextDatum(MR_DATUM);
  tft.drawString(src, W - 6, fy, 2);
}

}  // namespace

// ---------------------------------------------------------------- setup / loop

void setup() {
  Serial.begin(115200);
#ifdef LED_R_PIN
  pinMode(LED_R_PIN, OUTPUT);
  pinMode(LED_G_PIN, OUTPUT);
  pinMode(LED_B_PIN, OUTPUT);
#endif
  tft.init();
  tft.setRotation(1);  // landscape
  drawMessage("Train Tracker", "Connecting to " WIFI_SSID "...");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  configTzTime(TZ_INFO, "pool.ntp.org", "time.nist.gov");

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) delay(200);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("wifi: %s\n", WiFi.localIP().toString().c_str());
    drawMessage("Train Tracker", "Getting the time...");
    start = millis();
    while (!timeValid() && millis() - start < 10000) delay(200);
  } else {
    Serial.println("wifi: not connected, will keep trying");
  }
}

void loop() {
  static uint32_t lastKey = 0;

  if (WiFi.status() == WL_CONNECTED &&
      (!gFetchedOnce || millis() - gLastFetchMs >= FETCH_INTERVAL_S * 1000UL)) {
    gLastFetchMs = millis();
    fetchLive();
  }

  if (!timeValid()) {
    uint32_t key = 1 + (WiFi.status() == WL_CONNECTED);
    if (key != lastKey) {
      drawMessage("Waiting for time", WiFi.status() == WL_CONNECTED ? "Contacting time server..."
                                                                    : "No Wi-Fi - check secrets.h");
      lastKey = key;
    }
    delay(250);
    return;
  }

  // Redraw only when something visible changes (about once a minute).
  time_t now = time(nullptr);
  Board b = buildBoard(now);
  uint32_t key = 0x811C9DC5u;
  auto mix = [&key](uint32_t v) { key = (key ^ v) * 16777619u; };
  mix((uint32_t)(now / 60));
  mix(b.count);
  for (int i = 0; i < b.count; i++) {
    mix((uint32_t)b.trains[i].dep);
    mix((uint32_t)b.trains[i].arr);
    mix((uint32_t)((b.trains[i].dep - now) / 60));
  }
  mix(b.live | (b.pastEnd << 1) | ((WiFi.status() == WL_CONNECTED) << 2));
  if (key != lastKey) {
    drawBoard(b, now);
    lastKey = key;
  }
  delay(250);
}
