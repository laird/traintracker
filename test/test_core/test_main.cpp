// Core: GTFS-realtime decoding, timetables, settings, colors, downloaded timetables.
#include "../helpers/helpers.h"
#include "service_notes.h"
#include "mbta_v3.h"
#include "netblob.h"
#include "settings.h"
#include "urgency.h"



static Resolved irvingtonIn() { return resolve(Query()); }  // defaults: Metro-North, Irvington, Hudson, toward NYC
static const NetData& mnr() { return *agencyByKey("mnr"); }
static const char* stationName(const NetData& net, int i) { return i >= 0 && i < net.numStations ? net.stations[i].name : "?"; }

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
      entity("HAR", {stu("25", 1160), stu("1", 4100)}, 0, "2"),                            // other line
  });
  Departure out[8];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  GtfsRtResult r = parseGtfsRt(src, f.b.size(), irvingtonIn(), 1000, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL_UINT64(1700000000, r.feedTimestamp);
  TEST_ASSERT_EQUAL(9, r.tripsSeen);
  TEST_ASSERT_EQUAL(5, r.matched);  // SB1, SB0, SB2, UNK, and CAN (marked)
  TEST_ASSERT_EQUAL(4, n);
  TEST_ASSERT_EQUAL_STRING("SB2", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("SB1", out[1].trip);
  TEST_ASSERT_EQUAL_STRING("UNK", out[2].trip);
  // The canceled trip is kept, marked, so the screen can say it's cancelled.
  TEST_ASSERT_EQUAL_STRING("CAN", out[3].trip);
  TEST_ASSERT_TRUE(out[3].cancelled);
  for (int i = 0; i < 3; i++) TEST_ASSERT_FALSE(out[i].cancelled);
  TEST_ASSERT_EQUAL_INT64(4000, out[1].arr);
  TEST_ASSERT_EQUAL_STRING("Grand Central", stationName(mnr(), out[1].term));
  TEST_ASSERT_EQUAL_STRING("GCT", out[1].dest);
  TEST_ASSERT_EQUAL_STRING("Hudson", mnr().lines[out[1].line].name);
  TEST_ASSERT_TRUE(out[0].live);

  // Outbound from Irvington: NB1 only (its last stop is Tarrytown).
  n = 0;
  MemorySource src2(f.b.data(), f.b.size());
  r = parseGtfsRt(src2, 0, resolve(query("mnr", "25", "1", false)), 0, out, &n, 8);  // length unknown: to EOF
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("NB1", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("Tarrytown", out[0].dest);

  // Any line: HAR is accepted too.
  n = 0;
  MemorySource src3(f.b.data(), f.b.size());
  parseGtfsRt(src3, f.b.size(), resolve(query("mnr", "25", "", true)), 1000, out, &n, 8);
  TEST_ASSERT_EQUAL(5, n);  // (with the marked cancelled one)
}

void test_direction_id_wins() {
  // A feed that says direction_id=0 (outbound on Metro-North) overrides the stop order.
  Pb f = feed({entity("D0", {stu("25", 1100), stu("1", 4000)}, 0, "1", 0)});
  Departure out[2];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  parseGtfsRt(src, f.b.size(), irvingtonIn(), 0, out, &n, 2);
  TEST_ASSERT_EQUAL(0, n);
}

void test_delay_track_status() {
  Pb f = feed({
      entity("LATE", {stu("27", 1000), stu("25", 1400, 0, 300, "2", "Late"), stu("1", 4300, 0, 300)}),
      entity("BUS", {stu("25", 1500, 0, 0, nullptr, "Bus"), stu("1", 4500)}),
      entity("GONE", {stu("25", 1100, 0, 0, "1", "Departed"), stu("1", 4100)}),
      entity("EARLY", {stu("25", 1600, 0, -60, "1", "On-Time"), stu("1", 4600)}),
  });
  Departure out[8];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  GtfsRtResult r = parseGtfsRt(src, f.b.size(), irvingtonIn(), 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(3, n);  // GONE has departed
  TEST_ASSERT_EQUAL_STRING("LATE", out[0].trip);
  TEST_ASSERT_EQUAL(300, out[0].delaySec);
  TEST_ASSERT_TRUE(out[0].lateBy(2));
  TEST_ASSERT_EQUAL(5, out[0].lateMinutes());
  TEST_ASSERT_EQUAL_STRING("2", out[0].track);
  TEST_ASSERT_EQUAL_STRING("Late", out[0].status);
  TEST_ASSERT_TRUE(out[1].bus());
  TEST_ASSERT_FALSE(out[1].lateBy(2));
  TEST_ASSERT_EQUAL(-60, out[2].delaySec);
  TEST_ASSERT_FALSE(out[2].lateBy(2));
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

void test_iso8601() {
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T09:59:40-05:00"));
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T14:59:40Z"));
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T10:59:40.000-04:00"));
  TEST_ASSERT_EQUAL_INT64(0, parseIso8601("soon"));
  TEST_ASSERT_EQUAL_INT64(0, parseIso8601(nullptr));
}

void test_registry() {
  TEST_ASSERT_EQUAL(3, numCities());
  TEST_ASSERT_EQUAL_STRING("GMT0BST,M3.5.0/1,M10.5.0", cityOf(*providerByKey("tfl")).tz);
  TEST_ASSERT_EQUAL_STRING("Boston", cityOf(*providerByKey("mbtabus")).name);
  for (int i = 0; i < numProviders(); i++) {
    Provider& p = providerAt(i);
    TEST_ASSERT_NOT_NULL(cityByKey(p.cityKey()));
    TEST_ASSERT_TRUE(p.timetable() != nullptr || p.searchHint() != nullptr);  // one way to pick a stop
  }
  TEST_ASSERT_EQUAL(4, numCredFields());  // njtUser, njtPass, mbtaKey (shared), tflKey
  char enc[64];
  urlEncode("Oxford Circus & co/1", enc, sizeof enc);
  TEST_ASSERT_EQUAL_STRING("Oxford%20Circus%20%26%20co%2F1", enc);
}

// ---- date-independent schedule tests --------------------------------------
// The three tests below used to pin calendar dates (2026-11-29/30). Every
// weekly feed roll moved the timetable's first date past them, so they broke
// again each time the feed was regenerated. They now find their dates in
// whatever feed is compiled in, and cross-check one query against another
// instead of hardcoding train times.

// Local time for a YYYYMMDD date at h:mi.
static time_t dateTime(uint32_t date, int h, int mi) {
  return localTime((int)(date / 10000), (int)((date / 100) % 100), (int)(date % 100), h, mi);
}

// Calendar date (YYYYMMDD) of a time, in the test timezone.
static uint32_t dateOf(time_t t) {
  struct tm lt;
  localtime_r(&t, &lt);
  return (uint32_t)((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
}

static int dateWeekday(uint32_t date) {
  time_t t = dateTime(date, 12, 0);
  struct tm lt;
  localtime_r(&t, &lt);
  return lt.tm_wday;
}

// First date in the feed with the given weekday (0 = Sunday), 0 if none.
static uint32_t firstDateWithWeekday(int wday) {
  for (int i = 0; i < mnr().numDates; i++) {
    uint32_t d = mnr().dates[i].date;
    if (dateWeekday(d) == wday) return d;
  }
  return 0;
}

// First date after `date` in the feed with the given weekday, 0 if none.
static uint32_t nextDateWithWeekday(uint32_t date, int wday) {
  for (int i = 0; i < mnr().numDates; i++) {
    uint32_t d = mnr().dates[i].date;
    if (d > date && dateWeekday(d) == wday) return d;
  }
  return 0;
}

void test_schedule_sunday_morning() {
  uint32_t sunday = firstDateWithWeekday(0);
  TEST_ASSERT_NOT_EQUAL(0, sunday);
  Departure out[4];
  int n = 0;
  ScheduleInfo info = addScheduled(irvingtonIn(), dateTime(sunday, 9, 11), out, &n, 4);
  TEST_ASSERT_FALSE(info.pastEnd);
  TEST_ASSERT_EQUAL(4, n);
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_EQUAL(sunday, dateOf(out[i].dep));  // all on that Sunday
    TEST_ASSERT_EQUAL_STRING("GCT", out[i].dest);
    TEST_ASSERT_FALSE(out[i].live);  // scheduled, not live
    if (i) TEST_ASSERT_GREATER_THAN_INT64(out[i - 1].dep, out[i].dep);  // sorted
  }
  // Cross-check: the first departure at/after 09:11 is the first one at/after
  // 09:11 in the same Sunday's list, queried from 00:01.
  Departure early[16];
  int m = 0;
  addScheduled(irvingtonIn(), dateTime(sunday, 0, 1), early, &m, 16);
  TEST_ASSERT_GREATER_THAN(0, m);
  time_t nineEleven = dateTime(sunday, 9, 11);
  int k = 0;
  while (k < m && early[k].dep < nineEleven) k++;
  TEST_ASSERT_LESS_THAN(m, k);
  TEST_ASSERT_EQUAL_INT64(early[k].dep, out[0].dep);
  TEST_ASSERT_EQUAL_STRING(early[k].dest, out[0].dest);
}

void test_schedule_after_midnight() {
  uint32_t sunday = firstDateWithWeekday(0);
  uint32_t monday = nextDateWithWeekday(sunday, 1);
  TEST_ASSERT_NOT_EQUAL(0, sunday);
  TEST_ASSERT_NOT_EQUAL(0, monday);
  Departure out[2];
  int n = 0;
  addScheduled(irvingtonIn(), dateTime(monday, 0, 5), out, &n, 2);
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL(monday, dateOf(out[0].dep));  // past midnight, Sunday's service day
  // Cross-check: the first departure at/after 00:05 Monday is the first one
  // at/after 00:05 in Sunday's list, queried from Sunday 23:59 (the -1-day
  // offset: Sunday's service runs past midnight).
  Departure late[8];
  int m = 0;
  addScheduled(irvingtonIn(), dateTime(sunday, 23, 59), late, &m, 8);
  TEST_ASSERT_GREATER_THAN(0, m);
  time_t afterMidnight = dateTime(monday, 0, 5);
  int k = 0;
  while (k < m && late[k].dep < afterMidnight) k++;
  TEST_ASSERT_LESS_THAN(m, k);
  TEST_ASSERT_EQUAL_INT64(late[k].dep, out[0].dep);
  TEST_ASSERT_EQUAL_STRING(late[k].dest, out[0].dest);
}

void test_schedule_late_evening_rolls_to_tomorrow() {
  uint32_t wed = firstDateWithWeekday(3);  // a weekday inside the feed
  uint32_t thu = nextDateWithWeekday(wed, 4);
  TEST_ASSERT_NOT_EQUAL(0, wed);
  TEST_ASSERT_NOT_EQUAL(0, thu);
  Departure out[6];
  int n = 0;
  addScheduled(irvingtonIn(), dateTime(wed, 23, 59), out, &n, 6);
  TEST_ASSERT_GREATER_THAN(0, n);
  for (int i = 1; i < n; i++) TEST_ASSERT_GREATER_THAN_INT64(out[i - 1].dep, out[i].dep);  // sorted
  // The first result on the next calendar day is the first departure of a
  // direct next-day 00:01 query (the +1-day offset at work).
  time_t nextDayStart = dateTime(thu, 0, 1);
  int k = 0;
  while (k < n && out[k].dep < nextDayStart) k++;
  TEST_ASSERT_LESS_THAN(n, k);  // at least one result falls on the next day
  TEST_ASSERT_EQUAL(thu, dateOf(out[k].dep));
  Departure next[2];
  int m = 0;
  addScheduled(irvingtonIn(), nextDayStart, next, &m, 2);
  TEST_ASSERT_GREATER_THAN(0, m);
  TEST_ASSERT_EQUAL_INT64(next[0].dep, out[k].dep);
  TEST_ASSERT_EQUAL_STRING(next[0].dest, out[k].dest);
}

void test_schedule_past_end_uses_weekday() {
  Departure out[2];
  int n = 0;
  ScheduleInfo info = addScheduled(irvingtonIn(), localTime(2027, 9, 6, 7, 0), out, &n, 2);
  TEST_ASSERT_TRUE(info.pastEnd);
  TEST_ASSERT_EQUAL(2, n);
}

void test_common_destinations() {
  int dest[3];
  int n = commonDestinations(irvingtonIn(), true, dest, 3);
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("Grand Central", mnr().stations[dest[0]].name);
  n = commonDestinations(irvingtonIn(), false, dest, 3);
  TEST_ASSERT_GREATER_THAN(0, n);
  printf("Irvington outbound goes to:");
  for (int i = 0; i < n; i++) printf(" %s", mnr().stations[dest[i]].name);
  printf("\n");
}

void test_station_lookup() {
  const NetData& mbta = *agencyByKey("mbta");
  int sst = stationIndex(mbta, "place-sstat");
  TEST_ASSERT_TRUE(sst >= 0);
  TEST_ASSERT_EQUAL(sst, stationIndex(mbta, "NEC-2287-13"));  // a platform: its parent station
  TEST_ASSERT_EQUAL(-1, stationIndex(mbta, "nope"));
  const NetData& njt = *agencyByKey("njt");
  TEST_ASSERT_EQUAL(lineIndex(njt, "11|12"), lineIndex(njt, "12"));  // merged line, either route id
  TEST_ASSERT_EQUAL_STRING("North Jersey Coast", njt.lines[lineIndex(njt, "11")].name);
  TEST_ASSERT_EQUAL(4, numAgencies());
}

void test_settings_form() {
  Settings s;
  struct { const char* k; const char* v; } form[] = {
      {"ssid", "My Net"}, {"password", "p@ss word"}, {"agency", "lirr"}, {"stop", "217"}, {"route", "7"},
      {"dir", "out"}, {"too_late", "9"}, {"leave_from", "8"}, {"leave_to", "6"}, {"get_ready", "30"},
      {"late_ring", "4"}};
  for (auto& f : form) applyFormField(s, f.k, f.v);
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("My Net", s.ssid);
  TEST_ASSERT_EQUAL_STRING("p@ss word", s.password);
  TEST_ASSERT_EQUAL_STRING("lirr", s.query.agency);
  TEST_ASSERT_EQUAL_STRING("217", s.query.stop);
  TEST_ASSERT_EQUAL_STRING("7", s.query.route);
  TEST_ASSERT_FALSE(s.query.inbound);
  TEST_ASSERT_EQUAL(8, s.timing.leaveFrom);
  TEST_ASSERT_EQUAL(8, s.timing.leaveTo);   // raised to leave_from
  TEST_ASSERT_EQUAL(8, s.timing.tooLate);   // never skips a train you could leave for in time
  TEST_ASSERT_EQUAL(30, s.timing.getReady);
  TEST_ASSERT_EQUAL(4, s.timing.lateRing);

  applyFormField(s, "ssid", "My Net");
  applyFormField(s, "password", "");
  TEST_ASSERT_EQUAL_STRING("p@ss word", s.password);  // same network, blank: kept
  applyFormField(s, "ssid", "Cafe");
  applyFormField(s, "password", "");
  TEST_ASSERT_EQUAL_STRING("", s.password);  // new network: cleared

  applyFormField(s, "njtUser", "me");
  applyFormField(s, "njtPass", "pw1");
  applyFormField(s, "njtPass", "");  // blank secret: keeps the saved one
  CredValues njt = credsFor(s, *providerByKey("njt"));
  TEST_ASSERT_EQUAL_STRING("me", njt[0]);
  TEST_ASSERT_EQUAL_STRING("pw1", njt[1]);
  TEST_ASSERT_EQUAL_STRING("", credsFor(s, *providerByKey("tfl"))[0]);

  applyFormField(s, "route", "6");  // Long Beach line ...
  applyFormField(s, "stop", "65");  // ... doesn't stop at Far Rockaway
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("", s.query.route);  // -> any line
  applyFormField(s, "stop", "nope");
  TEST_ASSERT_NOT_NULL(validateSettings(s));
  applyFormField(s, "agency", "amtrak");
  TEST_ASSERT_NOT_NULL(validateSettings(s));
}

void test_settings_search_provider_form() {
  // Exactly what the setup page posted for a London Tube platform.
  Settings s;
  strcpy(s.ssid, "HomeNet");
  struct { const char* k; const char* v; } form[] = {
      {"agency", "tfl"}, {"tflKey", ""}, {"dir", "in"}, {"stop", "940GZZLUOXC"}, {"stop_name", "Oxford Circus"},
      {"route", "victoria"}, {"dirf", "Northbound - Platform 6"}, {"leave_from", "11"}, {"leave_to", "15"}};
  for (auto& f : form) applyFormField(s, f.k, f.v);
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("tfl", s.query.agency);
  TEST_ASSERT_EQUAL_STRING("Oxford Circus", s.query.stopName);
  TEST_ASSERT_EQUAL_STRING("Northbound - Platform 6", s.query.dir);
  TEST_ASSERT_EQUAL_STRING("London", cityOf(*providerByKey(s.query.agency)).name);
  // A search provider may be saved before a stop is picked (picked later, online).
  applyFormField(s, "stop", "");
  TEST_ASSERT_NULL(validateSettings(s));
  // Unknown provider with a stop: refused.
  applyFormField(s, "agency", "paris");
  applyFormField(s, "stop", "x");
  TEST_ASSERT_NOT_NULL(validateSettings(s));
}


// Exactly what the setup page posts for "New York > Irvington > To Grand Central".
void test_settings_unified_form() {
  Settings s;
  strcpy(s.ssid, "HomeNet");
  struct { const char* k; const char* v; } form[] = {{"city", "nyc"}, {"agency", "mnr"}, {"stop", "25"},
      {"stop_name", "Irvington"}, {"route", ""}, {"dirf", "in"}};
  for (auto& f : form) applyFormField(s, f.k, f.v);
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_TRUE(s.query.inbound);
  TEST_ASSERT_EQUAL_STRING("", s.query.dir);  // railroads keep it as inbound
  TEST_ASSERT_EQUAL_STRING("Irvington", s.query.stopName);
  applyFormField(s, "dirf", "out");
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_FALSE(s.query.inbound);
  // The stop decides the city.
  applyFormField(s, "city", "lon");
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("nyc", s.city);
  // Wi-Fi + city only (no stop yet): allowed, picked later online.
  Settings t;
  strcpy(t.ssid, "HomeNet");
  applyFormField(t, "city", "lon");
  applyFormField(t, "agency", "");
  applyFormField(t, "stop", "");
  TEST_ASSERT_NULL(validateSettings(t));
  TEST_ASSERT_FALSE(t.hasStop());
  applyFormField(t, "city", "paris");
  TEST_ASSERT_NOT_NULL(validateSettings(t));
}

// ---- downloaded timetables (.ttd) ----

static std::vector<uint8_t> gBlob;  // must outlive the loaded tables

static bool loadBlob(const char* path, LoadedNet* out) {
  gBlob = readFile(path);
  if (gBlob.empty()) return false;
  const char* err = nullptr;
  bool ok = loadNetBlob(gBlob.data(), gBlob.size(), out, &err);
  if (!ok) printf("load failed: %s\n", err);
  return ok;
}

// A downloaded timetable gives exactly the same answers as the compiled-in one.
void test_netblob_matches_builtin() {
  for (const char* key : {"mbta", "lirr"}) {
    char path[64];
    snprintf(path, sizeof path, "test/data/%s.ttd", key);
    LoadedNet ln;
    TEST_ASSERT_TRUE_MESSAGE(loadBlob(path, &ln), path);
    const NetData& a = ln.data;
    const NetData& b = *agencyByKey(key);
    TEST_ASSERT_EQUAL_STRING(b.key, a.key);
    TEST_ASSERT_EQUAL_STRING(b.name, a.name);
    TEST_ASSERT_EQUAL_STRING(b.hubName, a.hubName);
    TEST_ASSERT_EQUAL(b.numStations, a.numStations);
    TEST_ASSERT_EQUAL(b.numLines, a.numLines);
    TEST_ASSERT_EQUAL(b.numAliases, a.numAliases);
    TEST_ASSERT_EQUAL(b.inboundDirectionId, a.inboundDirectionId);
    for (int i = 0; i < a.numStations; i++) {
      TEST_ASSERT_EQUAL_STRING(b.stations[i].id, a.stations[i].id);
      TEST_ASSERT_EQUAL_STRING(b.stations[i].shortName, a.stations[i].shortName);
      TEST_ASSERT_EQUAL(b.stations[i].lines, a.stations[i].lines);
    }
    // Same departures from every station, both ways, on a weekday and a Sunday
    // taken from the blob's own date range (pinning calendar dates broke when
    // the weekly feed rolled past them: the fresh MBTA blob starts after the
    // compiled-in table's last date, 2026-12-12, so Dec 2/6 returned nothing).
    // Exact equality only holds when the blob is the same generation as the
    // compiled-in table; a newer blob (the weekly publish gate) is instead
    // checked to load and actually produce departures.
    const bool sameGeneration = a.version == b.version;
    time_t whens[2] = {0, 0};
    for (int i = 0; i < a.numDates && (!whens[0] || !whens[1]); i++) {
      int wday = dateWeekday(a.dates[i].date);
      if (wday == 3 && !whens[0]) whens[0] = dateTime(a.dates[i].date, 6, 0);
      if (wday == 0 && !whens[1]) whens[1] = dateTime(a.dates[i].date, 13, 0);
    }
    TEST_ASSERT_NOT_EQUAL(0, whens[0]);
    TEST_ASSERT_NOT_EQUAL(0, whens[1]);
    int compared = 0;
    for (int s = 0; s < a.numStations; s++)
      for (int dir = 0; dir < 2; dir++)
        for (time_t when : whens) {
          Resolved ra, rb;
          ra.net = &a;
          rb.net = &b;
          ra.station = rb.station = s;
          ra.inbound = rb.inbound = dir;
          Departure da[6], db[6];
          int na = 0, nb = 0;
          addScheduled(ra, when, da, &na, 6);
          if (sameGeneration) {
            addScheduled(rb, when, db, &nb, 6);
            TEST_ASSERT_EQUAL(nb, na);
            for (int i = 0; i < na; i++) {
              TEST_ASSERT_EQUAL_INT64(db[i].dep, da[i].dep);
              TEST_ASSERT_EQUAL_STRING(db[i].dest, da[i].dest);
            }
          }
          compared += na;
          TEST_ASSERT_EQUAL(stationIndex(b, b.stations[s].id), stationIndex(a, a.stations[s].id));
        }
    printf("%s: %d departures %s\n", key, compared, sameGeneration ? "identical" : "in fresh blob");
    TEST_ASSERT_GREATER_THAN(500, compared);
    freeLoadedNet(&ln);
  }
}

void test_netblob_rejects_corrupt() {
  std::vector<uint8_t> good = readFile("test/data/mbta.ttd");
  TEST_ASSERT_FALSE(good.empty());
  LoadedNet ln;
  const char* err = nullptr;
  std::vector<uint8_t> b = good;
  b[0] = 'X';  // magic
  TEST_ASSERT_FALSE(loadNetBlob(b.data(), b.size(), &ln, &err));
  TEST_ASSERT_EQUAL_STRING("not a timetable", err);
  b = good;  // truncated download
  TEST_ASSERT_FALSE(loadNetBlob(b.data(), b.size() / 2, &ln, &err));
  TEST_ASSERT_EQUAL_STRING("wrong size", err);
  b = good;  // a section offset pointing past the end
  b[108] = 0xFF;
  b[109] = 0xFF;
  b[110] = 0xFF;
  TEST_ASSERT_FALSE(loadNetBlob(b.data(), b.size(), &ln, &err));
  b = good;  // a station/day entry naming a list that doesn't exist
  uint32_t sd = b[144] | (b[145] << 8) | (b[146] << 16) | (b[147] << 24);
  b[sd] = 0xFF;
  b[sd + 1] = 0xFF;
  TEST_ASSERT_FALSE(loadNetBlob(b.data(), b.size(), &ln, &err));
  TEST_ASSERT_EQUAL_STRING("corrupt entries", err);
  char key[8];
  TEST_ASSERT_EQUAL(0, netBlobVersion(good.data(), 10, key, sizeof key));
  TEST_ASSERT_GREATER_THAN(20260000, netBlobVersion(good.data(), good.size(), key, sizeof key));
  TEST_ASSERT_EQUAL_STRING("mbta", key);
}

// A newer download replaces the compiled-in table; an older or equal one doesn't.
void test_downloaded_net_takes_over() {
  std::vector<uint8_t> blob = readFile("test/data/mbta.ttd");
  LoadedNet same;
  const char* err = nullptr;
  TEST_ASSERT_TRUE(loadNetBlob(blob.data(), blob.size(), &same, &err));
  same.data.version = builtinVersion("mbta");  // not newer
  TEST_ASSERT_FALSE(useDownloadedNet(&same.data));
  TEST_ASSERT_TRUE(agencyByKey("mbta") != &same.data);
  same.data.version = builtinVersion("mbta") + 7;  // a week newer
  TEST_ASSERT_TRUE(useDownloadedNet(&same.data));
  TEST_ASSERT_TRUE(agencyByKey("mbta") == &same.data);
  TEST_ASSERT_EQUAL_STRING("South Station", agencyByKey("mbta")->stations[stationIndex(*agencyByKey("mbta"), "place-sstat")].name);
  clearDownloadedNets();
  TEST_ASSERT_TRUE(agencyByKey("mbta") != &same.data);
  freeLoadedNet(&same);
}

void test_wifi_qr_text() {
  char buf[96];
  TEST_ASSERT_TRUE(wifiQrText("TrainTracker-1A2B", "train1a2b", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:TrainTracker-1A2B;P:train1a2b;;", buf);
  TEST_ASSERT_TRUE(wifiQrText("a;b", "", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:a\\;b;;", buf);
  // The device's setup network ("TT-XXX" + 8 hex chars) must stay within 32
  // bytes: the most a version 2 (25x25) QR code holds, the size the round screen shows.
  TEST_ASSERT_TRUE(wifiQrText("TT-A2B", "3fa2b19c", buf, sizeof buf));
  TEST_ASSERT_EQUAL(32, (int)strlen(buf));
  TEST_ASSERT_FALSE(wifiQrText("long-network-name", "long-password", buf, 20));
  TEST_ASSERT_EQUAL(19, (int)strlen(buf));
}

void test_colors() {
  Timing t;  // too late < 5, red 5..10, green 11..15, get ready 16..20, relax beyond
  Rgb red = urgencyColor(10, t), red5 = urgencyColor(5, t);
  TEST_ASSERT_EQUAL(210, red.r);
  TEST_ASSERT_EQUAL(red.g, red5.g);
  Rgb g11 = urgencyColor(11, t), g15 = urgencyColor(15, t);
  TEST_ASSERT_EQUAL(190, g11.g);
  TEST_ASSERT_EQUAL(g11.r, g15.r);
  Rgb b16 = urgencyColor(16, t), b60 = urgencyColor(60, t);
  TEST_ASSERT_EQUAL(235, b16.b);
  TEST_ASSERT_EQUAL(150, b60.b);  // deeper blue far out
  TEST_ASSERT_TRUE(urgencyColor(30, t).b < b16.b);
  TEST_ASSERT_TRUE(isRed(10, t));
  TEST_ASSERT_FALSE(isRed(11, t));
  TEST_ASSERT_EQUAL(255, textColorFor(red).r);  // white text on all three
  TEST_ASSERT_EQUAL(255, textColorFor(g11).r);
  TEST_ASSERT_EQUAL(255, textColorFor(b16).r);
  TEST_ASSERT_EQUAL_STRING("Run!", urgencyShortMessage(10, t));
  TEST_ASSERT_EQUAL_STRING("Go now", urgencyShortMessage(11, t));
  TEST_ASSERT_EQUAL_STRING("Go now", urgencyShortMessage(15, t));
  TEST_ASSERT_EQUAL_STRING("Ready", urgencyShortMessage(20, t));
  TEST_ASSERT_EQUAL_STRING("Relax", urgencyShortMessage(21, t));
  TEST_ASSERT_EQUAL_STRING("Run for it!", urgencyMessage(6, t));

  // Someone 6 minutes from the platform who likes a 3-minute window and an early warning.
  Timing walk;
  walk.tooLate = 3;
  walk.leaveFrom = 6;
  walk.leaveTo = 8;
  walk.getReady = 25;
  TEST_ASSERT_TRUE(isRed(5, walk));
  TEST_ASSERT_EQUAL(190, urgencyColor(7, walk).g);
  TEST_ASSERT_EQUAL_STRING("Ready", urgencyShortMessage(24, walk));

  // normalize() puts out-of-order values in order.
  Timing bad;
  bad.tooLate = 40;
  bad.leaveFrom = 20;
  bad.leaveTo = 10;
  bad.getReady = 5;
  bad.normalize();
  TEST_ASSERT_EQUAL(20, bad.tooLate);
  TEST_ASSERT_EQUAL(20, bad.leaveTo);
  TEST_ASSERT_EQUAL(20, bad.getReady);
  TEST_ASSERT_EQUAL_HEX16(0x07E0, toRgb565({0, 255, 0}));
}

void test_late_threshold() {
  Departure d;
  d.live = true;
  d.delaySec = 150;  // 2.5 minutes
  TEST_ASSERT_TRUE(d.lateBy(2));
  TEST_ASSERT_TRUE(d.lateBy(3));   // rounds like the "+3 late" shown
  TEST_ASSERT_FALSE(d.lateBy(4));
  TEST_ASSERT_FALSE(d.lateBy(0));  // 0 = ring off
  TEST_ASSERT_EQUAL(3, d.lateMinutes());
}

void test_service_note_text() {
  ServiceNote n;
  TEST_ASSERT_TRUE(noteFromText("Buses replace trains between Southeast and Wassaic", &n));
  TEST_ASSERT_EQUAL_STRING("Buses", n.title);
  TEST_ASSERT_TRUE(noteFromText("NEC trains are subject to 15 minute delays due to Amtrak signal problems.", &n));
  TEST_ASSERT_EQUAL_STRING("Delays", n.title);
  TEST_ASSERT_EQUAL_STRING("NEC trains are subject to 15 minute delays due to Amtrak signal problems", n.text);
  TEST_ASSERT_TRUE(noteFromText("Westbound trains skip Elmont-UBS Arena, Queens Village, and Hollis", &n));
  TEST_ASSERT_EQUAL_STRING("Skipped stops", n.title);
  TEST_ASSERT_TRUE(noteFromText("Service is suspended between Croton-Harmon and Poughkeepsie", &n));
  TEST_ASSERT_EQUAL(5, n.priority);
  // Not news to act on, or about one train only.
  TEST_ASSERT_FALSE(noteFromText("Extra Shoppers Special trains are running between New Haven and Grand Central", &n));
  TEST_ASSERT_FALSE(noteFromText("The Hudson, Harlem, and New Haven Lines run on a Friday schedule", &n));
  TEST_ASSERT_FALSE(noteFromText("The elevator at Yonkers is out of service", &n));
  TEST_ASSERT_FALSE(noteFromText("Lowell Line Train 3039 (8:45 PM from North Station) is operating 1 hour late", &n));
  // Long texts are cut at a word, with "...".
  char out[24];
  shortenText(out, sizeof out, "No service between Brixton and Victoria due to a signal failure");
  TEST_ASSERT_EQUAL_STRING("No service between...", out);
  // In priority order, without duplicates.
  ServiceNote list[3];
  int k = 0;
  ServiceNote a, b;
  noteFromText("Trains are subject to delays", &a);
  noteFromText("Service is suspended", &b);
  addNote(list, &k, 3, a);
  addNote(list, &k, 3, b);
  addNote(list, &k, 3, a);
  TEST_ASSERT_EQUAL(2, k);
  TEST_ASSERT_EQUAL_STRING("Suspended", list[0].title);
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_synthetic_feed);
  RUN_TEST(test_direction_id_wins);
  RUN_TEST(test_delay_track_status);
  RUN_TEST(test_truncated_feed);
  RUN_TEST(test_capacity_keeps_earliest);
  RUN_TEST(test_iso8601);
  RUN_TEST(test_registry);
  RUN_TEST(test_schedule_sunday_morning);
  RUN_TEST(test_schedule_after_midnight);
  RUN_TEST(test_schedule_late_evening_rolls_to_tomorrow);
  RUN_TEST(test_schedule_past_end_uses_weekday);
  RUN_TEST(test_common_destinations);
  RUN_TEST(test_station_lookup);
  RUN_TEST(test_settings_form);
  RUN_TEST(test_settings_search_provider_form);
  RUN_TEST(test_settings_unified_form);
  RUN_TEST(test_netblob_matches_builtin);
  RUN_TEST(test_netblob_rejects_corrupt);
  RUN_TEST(test_downloaded_net_takes_over);
  RUN_TEST(test_wifi_qr_text);
  RUN_TEST(test_colors);
  RUN_TEST(test_late_threshold);
  RUN_TEST(test_service_note_text);
  return UNITY_END();
}
