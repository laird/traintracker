// Host-side tests for lib/traincore. Run with:  pio test -e native
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unity.h>

#include <vector>

#include "gtfs_rt.h"
#include "network.h"
#include "settings.h"
#include "urgency.h"

// ---- tiny protobuf writer for synthetic feeds ----
struct Pb {
  std::vector<uint8_t> b;
  void varint(uint64_t v) {
    while (v >= 0x80) { b.push_back((uint8_t)(v | 0x80)); v >>= 7; }
    b.push_back((uint8_t)v);
  }
  void key(uint32_t f, uint32_t w) { varint((uint64_t)f << 3 | w); }
  void u(uint32_t f, uint64_t v) { key(f, 0); varint(v); }
  void s(uint32_t f, const char* str) { key(f, 2); varint(strlen(str)); b.insert(b.end(), str, str + strlen(str)); }
  void m(uint32_t f, const Pb& sub) { key(f, 2); varint(sub.b.size()); b.insert(b.end(), sub.b.begin(), sub.b.end()); }
};

Pb stu(const char* stop, uint64_t t, uint64_t rel = 0) {
  Pb ev; ev.u(2, t);
  Pb p; p.m(2, ev); p.m(3, ev); p.s(4, stop);
  if (rel) p.u(5, rel);
  return p;
}

Pb entity(const char* trip, std::vector<Pb> stops, uint64_t tripRel = 0) {
  Pb td; td.s(1, trip); td.s(5, "1");
  if (tripRel) td.u(4, tripRel);
  Pb tu;
  for (auto& s : stops) tu.m(2, s);  // stop_time_updates before trip: order must not matter
  tu.m(1, td);
  Pb e; e.s(1, trip); e.m(3, tu);
  return e;
}

Pb feed(std::vector<Pb> entities) {
  Pb h; h.s(1, "2.0"); h.u(3, 1700000000);
  Pb f; f.m(1, h);
  for (auto& e : entities) f.m(2, e);
  return f;
}

Query irvingtonIn() { return Query(); }  // defaults: Irvington, Hudson, toward NYC

void test_synthetic_feed() {
  Pb f = feed({
      entity("SB1", {stu("27", 1000), stu("25", 1100), stu("24", 1200), stu("1", 4000)}),  // inbound: keep
      entity("NB1", {stu("1", 900), stu("24", 3800), stu("25", 3900), stu("27", 4000)}),   // outbound: drop
      entity("SB0", {stu("25", 500), stu("1", 3500)}),                                     // already gone
      entity("CAN", {stu("25", 1200), stu("1", 4200)}, 3),                                 // canceled
      entity("SKP", {stu("25", 1300, 1), stu("1", 4300)}),                                 // skips Irvington
      entity("SB2", {stu("1", 3950), stu("25", 1050)}),                                    // out of order: still inbound
      entity("END", {stu("27", 1000), stu("25", 1100)}),                                   // terminates here
      entity("UNK", {stu("25", 1150), stu("9999", 1200), stu("24", 1250), stu("1", 4100)}),  // unknown stop ignored
  });
  Departure out[8];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  GtfsRtResult r = parseGtfsRt(src, f.b.size(), irvingtonIn(), 1000, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL_UINT64(1700000000, r.feedTimestamp);
  TEST_ASSERT_EQUAL(8, r.tripsSeen);
  TEST_ASSERT_EQUAL(4, r.matched);  // SB1, SB0, SB2, UNK
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_STRING("SB2", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("SB1", out[1].trip);
  TEST_ASSERT_EQUAL_STRING("UNK", out[2].trip);
  TEST_ASSERT_EQUAL_INT64(4000, out[1].arr);
  TEST_ASSERT_EQUAL_STRING("Grand Central", stationAt(out[1].term).name);
  TEST_ASSERT_EQUAL(1, out[1].route);
  TEST_ASSERT_TRUE(out[0].live);

  // Outbound from Irvington: NB1 only (its last stop is Tarrytown).
  Query out_q;
  out_q.inbound = false;
  n = 0;
  MemorySource src2(f.b.data(), f.b.size());
  r = parseGtfsRt(src2, 0, out_q, 0, out, &n, 8);  // length unknown: read to EOF
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("NB1", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("Tarrytown", stationAt(out[0].term).name);

  // Wrong line: nothing.
  Query harlem;
  harlem.route = 2;
  n = 0;
  MemorySource src3(f.b.data(), f.b.size());
  parseGtfsRt(src3, f.b.size(), harlem, 0, out, &n, 8);
  TEST_ASSERT_EQUAL(0, n);
}

void test_truncated_feed() {
  Pb f = feed({entity("SB1", {stu("25", 1100), stu("1", 4000)})});
  Departure out[4];
  for (size_t cut = 1; cut < f.b.size(); cut++) {
    int n = 0;
    MemorySource src(f.b.data(), cut);
    GtfsRtResult r = parseGtfsRt(src, f.b.size(), irvingtonIn(), 0, out, &n, 4);
    TEST_ASSERT_FALSE(r.ok);
  }
}

void test_capacity_keeps_earliest() {
  std::vector<Pb> es;
  char name[8];
  for (int i = 9; i >= 0; i--) {
    snprintf(name, sizeof name, "T%d", i);
    es.push_back(entity(name, {stu("25", 1000 + i * 100), stu("1", 5000 + i * 100)}));
  }
  Pb f = feed(es);
  Departure out[3];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  parseGtfsRt(src, f.b.size(), irvingtonIn(), 0, out, &n, 3);
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_INT64(1000, out[0].dep);
  TEST_ASSERT_EQUAL_INT64(1200, out[2].dep);
}

// A real feed captured from the MTA, if present (test/data/mnr.pb).
void test_real_feed() {
  FILE* fp = fopen("test/data/mnr.pb", "rb");
  if (!fp) TEST_IGNORE_MESSAGE("no test/data/mnr.pb");
  std::vector<uint8_t> buf(1 << 20);
  size_t len = fread(buf.data(), 1, buf.size(), fp);
  fclose(fp);
  Departure out[16];
  int n = 0;
  MemorySource src(buf.data(), len);
  GtfsRtResult r = parseGtfsRt(src, len, irvingtonIn(), 0, out, &n, 16);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_GREATER_THAN(0, n);
  printf("real feed: %d trips, %d to GCT, ts=%llu\n", r.tripsSeen, r.matched, (unsigned long long)r.feedTimestamp);
  for (int i = 0; i < n; i++) {
    time_t t = (time_t)out[i].dep;
    struct tm lt;
    localtime_r(&t, &lt);
    printf("  %02d:%02d  trip %s  to %s, %lld min ride\n", lt.tm_hour, lt.tm_min, out[i].trip,
           stationAt(out[i].term).name, (long long)(out[i].arr - out[i].dep) / 60);
    TEST_ASSERT_EQUAL_STRING("Grand Central", stationAt(out[i].term).name);
    TEST_ASSERT_GREATER_THAN(15 * 60, out[i].arr - out[i].dep);  // Irvington -> GCT is ~45-60 min
    TEST_ASSERT_LESS_THAN(90 * 60, out[i].arr - out[i].dep);
    if (i) TEST_ASSERT_TRUE(out[i].dep >= out[i - 1].dep);
  }
}

time_t localTime(int y, int mo, int d, int h, int mi) {
  struct tm t = {};
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
  return mktime(&t);
}

void test_schedule_sunday_morning() {
  // Sunday 2026-11-29 09:11: next trains are 9:22, 9:53, 10:22 (matches the live feed that morning).
  Departure out[4];
  int n = 0;
  ScheduleInfo info = addScheduled(irvingtonIn(), localTime(2026, 11, 29, 9, 11), out, &n, 4);
  TEST_ASSERT_FALSE(info.pastEnd);
  TEST_ASSERT_EQUAL(4, n);
  TEST_ASSERT_EQUAL_INT64(localTime(2026, 11, 29, 9, 22), out[0].dep);
  TEST_ASSERT_EQUAL_INT64(localTime(2026, 11, 29, 9, 53), out[1].dep);
  TEST_ASSERT_EQUAL_INT64(localTime(2026, 11, 29, 10, 22), out[2].dep);
  TEST_ASSERT_FALSE(out[0].live);
}

void test_schedule_after_midnight() {
  // 00:05 Monday: Sunday's 24:21 train (00:21 Monday) is still to come.
  Departure out[2];
  int n = 0;
  addScheduled(irvingtonIn(), localTime(2026, 11, 30, 0, 5), out, &n, 2);
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_INT64(localTime(2026, 11, 30, 0, 21), out[0].dep);
}

void test_schedule_late_evening_rolls_to_tomorrow() {
  Departure out[3];
  int n = 0;
  addScheduled(irvingtonIn(), localTime(2026, 11, 30, 23, 59), out, &n, 3);
  TEST_ASSERT_EQUAL(3, n);
  struct tm lt;
  time_t t = (time_t)out[2].dep;
  localtime_r(&t, &lt);
  TEST_ASSERT_EQUAL(1, lt.tm_mday);  // Dec 1st morning trains
}

void test_schedule_past_end_uses_weekday() {
  Departure out[2];
  int n = 0;
  ScheduleInfo info = addScheduled(irvingtonIn(), localTime(2027, 9, 6, 7, 0), out, &n, 2);
  TEST_ASSERT_TRUE(info.pastEnd);
  TEST_ASSERT_EQUAL(2, n);
}

void test_real_feed_all_stations() {
  // Every station/line/direction the picker offers decodes without error, and
  // live trains agree with the timetable's direction (same distance rule).
  FILE* fp = fopen("test/data/mnr.pb", "rb");
  if (!fp) TEST_IGNORE_MESSAGE("no test/data/mnr.pb");
  std::vector<uint8_t> buf(1 << 20);
  size_t len = fread(buf.data(), 1, buf.size(), fp);
  fclose(fp);
  int total = 0;
  for (int s = 0; s < numStations(); s++) {
    for (int dir = 0; dir < 2; dir++) {
      Query q;
      q.originStop = stationAt(s).stopId;
      q.route = 0;
      q.inbound = dir;
      Departure out[8];
      int n = 0;
      MemorySource src(buf.data(), len);
      GtfsRtResult r = parseGtfsRt(src, len, q, 0, out, &n, 8);
      TEST_ASSERT_TRUE(r.ok);
      total += r.matched;
      for (int i = 0; i < n; i++) {
        TEST_ASSERT_TRUE(out[i].term != 0xFF);
        int termDist = stationAt(out[i].term).distHm, here = stationAt(s).distHm;
        if (dir) TEST_ASSERT_TRUE(termDist < here);
        else TEST_ASSERT_TRUE(termDist > here);
      }
    }
  }
  printf("real feed: %d station departures matched across the network\n", total);
  TEST_ASSERT_GREATER_THAN(500, total);
}

void test_schedule_other_station() {
  // Stamford, New Canaan line, toward NYC: every train is route 4 or ends at GCT/Stamford-area.
  Query q;
  q.originStop = 124;  // Stamford
  q.route = 4;
  q.inbound = true;
  Departure out[6];
  int n = 0;
  addScheduled(q, localTime(2026, 12, 1, 7, 0), out, &n, 6);
  TEST_ASSERT_EQUAL(6, n);
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_EQUAL(4, out[i].route);
    TEST_ASSERT_LESS_THAN(stationAt(stationIndex(124)).distHm, stationAt(out[i].term).distHm);
  }
  // Outbound from Stamford on the New Canaan line ends at New Canaan.
  q.inbound = false;
  n = 0;
  addScheduled(q, localTime(2026, 12, 1, 7, 0), out, &n, 6);
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_EQUAL_STRING("New Canaan", stationAt(out[0].term).name);
}

void test_settings_form() {
  Settings s;
  struct { const char* k; const char* v; } form[] = {
      {"ssid", "My Net"}, {"password", "p@ss word"}, {"stop", "124"}, {"route", "4"},
      {"dir", "out"}, {"ideal", "99"}, {"min", "2"}};
  for (auto& f : form) {
    applyFormField(s, f.k, f.v);
  }
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("My Net", s.ssid);
  TEST_ASSERT_EQUAL_STRING("p@ss word", s.password);
  TEST_ASSERT_EQUAL(124, s.query.originStop);
  TEST_ASSERT_EQUAL(4, s.query.route);
  TEST_ASSERT_FALSE(s.query.inbound);
  TEST_ASSERT_EQUAL(60, s.idealMinutes);  // clamped
  TEST_ASSERT_EQUAL(2, s.minMinutes);

  applyFormField(s, "ssid", "My Net");
  applyFormField(s, "password", "");
  TEST_ASSERT_EQUAL_STRING("p@ss word", s.password);  // same network, blank: kept
  applyFormField(s, "ssid", "Cafe");
  applyFormField(s, "password", "");
  TEST_ASSERT_EQUAL_STRING("", s.password);  // new network: cleared

  applyFormField(s, "stop", "25");   // Irvington is not on the New Canaan line
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL(0, s.query.route);  // -> any line
  applyFormField(s, "stop", "4242");
  TEST_ASSERT_NOT_NULL(validateSettings(s));
}

void test_wifi_qr_text() {
  char buf[96];
  TEST_ASSERT_TRUE(wifiQrText("TrainTracker-1A2B", "train1a2b", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:TrainTracker-1A2B;P:train1a2b;;", buf);
  TEST_ASSERT_TRUE(wifiQrText("a;b", "", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:a\\;b;;", buf);
  TEST_ASSERT_FALSE(wifiQrText("long-network-name", "long-password", buf, 20));
  TEST_ASSERT_EQUAL(19, (int)strlen(buf));
}

void test_colors() {
  Rgb ideal = urgencyColor(10);
  TEST_ASSERT_EQUAL(0, ideal.r);
  TEST_ASSERT_EQUAL(210, ideal.g);
  Rgb late = urgencyColor(1);
  TEST_ASSERT_EQUAL(200, late.r);
  TEST_ASSERT_EQUAL(0, late.g);
  Rgb hurry = urgencyColor(7.5f);
  TEST_ASSERT_EQUAL(255, hurry.r);
  TEST_ASSERT_EQUAL(200, hurry.g);
  Rgb far = urgencyColor(90);
  TEST_ASSERT_EQUAL(60, far.r);
  TEST_ASSERT_EQUAL(150, far.b);
  // Monotonic-ish: red channel falls from 7.5 to 10, blue rises from 10 to 22.
  TEST_ASSERT_TRUE(urgencyColor(9).r < urgencyColor(8).r);
  TEST_ASSERT_TRUE(urgencyColor(18).b > urgencyColor(12).b);
  // Readable text.
  TEST_ASSERT_EQUAL(0, textColorFor(urgencyColor(7.5f)).r);      // yellow -> black text
  TEST_ASSERT_EQUAL(255, textColorFor(urgencyColor(40)).r);      // indigo -> white text
  TEST_ASSERT_EQUAL_STRING("Perfect - leave now", urgencyMessage(10));
  TEST_ASSERT_EQUAL_STRING("Run for it!", urgencyMessage(3));
  TEST_ASSERT_EQUAL_STRING("Relax", urgencyMessage(30));
  TEST_ASSERT_EQUAL_STRING("Leave now", urgencyShortMessage(10));
  TEST_ASSERT_EQUAL_HEX16(0x07E0, toRgb565({0, 255, 0}));
}

void setUp() {}
void tearDown() {}

int main() {
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
  tzset();
  UNITY_BEGIN();
  RUN_TEST(test_synthetic_feed);
  RUN_TEST(test_truncated_feed);
  RUN_TEST(test_capacity_keeps_earliest);
  RUN_TEST(test_real_feed);
  RUN_TEST(test_schedule_sunday_morning);
  RUN_TEST(test_schedule_after_midnight);
  RUN_TEST(test_schedule_late_evening_rolls_to_tomorrow);
  RUN_TEST(test_schedule_past_end_uses_weekday);
  RUN_TEST(test_real_feed_all_stations);
  RUN_TEST(test_schedule_other_station);
  RUN_TEST(test_settings_form);
  RUN_TEST(test_wifi_qr_text);
  RUN_TEST(test_colors);
  return UNITY_END();
}
