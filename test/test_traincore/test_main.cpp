// Host-side tests for lib/traincore. Run with:  pio test -e native
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unity.h>

#include <string>
#include <utility>
#include <vector>

#include "gtfs_rt.h"
#include "mbta_v3.h"
#include "njt.h"
#include "provider.h"
#include "network.h"
#include "settings.h"
#include "urgency.h"

// ---- helpers ---------------------------------------------------------------

struct Pb {  // tiny protobuf writer for synthetic feeds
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

Pb stu(const char* stop, uint64_t t, uint64_t rel = 0, int delay = 0, const char* track = nullptr,
       const char* status = nullptr) {
  Pb ev;
  if (delay) ev.u(1, (uint64_t)(int64_t)delay);
  ev.u(2, t);
  Pb p; p.m(2, ev); p.m(3, ev); p.s(4, stop);
  if (rel) p.u(5, rel);
  if (track || status) {  // MTA railroad extension, sent twice like the real feed
    Pb x;
    if (track) x.s(1, track);
    if (status) x.s(2, status);
    p.m(1005, x);
    Pb y;
    if (track) y.s(1, track);
    p.m(1005, y);
  }
  return p;
}

Pb entity(const char* trip, std::vector<Pb> stops, uint64_t tripRel = 0, const char* route = "1", int dir = -1) {
  Pb td; td.s(1, trip); td.s(5, route);
  if (tripRel) td.u(4, tripRel);
  if (dir >= 0) td.u(6, dir);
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

std::vector<uint8_t> readFile(const char* path) {
  std::vector<uint8_t> buf;
  FILE* fp = fopen(path, "rb");
  if (!fp) return buf;
  buf.resize(1 << 20);
  buf.resize(fread(buf.data(), 1, buf.size(), fp));
  fclose(fp);
  return buf;
}

Query query(const char* agency, const char* stop, const char* route, bool inbound) {
  Query q;
  strcpy(q.agency, agency);
  strcpy(q.stop, stop);
  strcpy(q.route, route);
  q.inbound = inbound;
  return q;
}

Resolved irvingtonIn() { return resolve(Query()); }  // defaults: Metro-North, Irvington, Hudson, toward NYC
const NetData& mnr() { return *agencyByKey("mnr"); }
const char* stationName(const NetData& net, int i) { return i >= 0 && i < net.numStations ? net.stations[i].name : "?"; }

time_t localTime(int y, int mo, int d, int h, int mi) {
  struct tm t = {};
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
  return mktime(&t);
}

// ---- GTFS-realtime (Metro-North / LIRR) ------------------------------------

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
  TEST_ASSERT_EQUAL(4, r.matched);  // SB1, SB0, SB2, UNK
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_STRING("SB2", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("SB1", out[1].trip);
  TEST_ASSERT_EQUAL_STRING("UNK", out[2].trip);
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
  TEST_ASSERT_EQUAL(4, n);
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

void test_real_mnr_feed() {
  std::vector<uint8_t> buf = readFile("test/data/mnr.pb");
  if (buf.empty()) TEST_IGNORE_MESSAGE("no test/data/mnr.pb");
  Departure out[16];
  int n = 0;
  MemorySource src(buf.data(), buf.size());
  GtfsRtResult r = parseGtfsRt(src, buf.size(), irvingtonIn(), 0, out, &n, 16);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_GREATER_THAN(10, n);
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_EQUAL_STRING("GCT", out[i].dest);
    TEST_ASSERT_GREATER_THAN(15 * 60, out[i].arr - out[i].dep);
    TEST_ASSERT_LESS_THAN(90 * 60, out[i].arr - out[i].dep);
    TEST_ASSERT_TRUE(out[i].status[0] != 0);  // MNR always sends a status
    if (i) TEST_ASSERT_TRUE(out[i].dep >= out[i - 1].dep);
  }
}

void test_real_mnr_delay() {
  // Second capture: train 3278962 (New Haven line) was 60 s late at stop 188.
  std::vector<uint8_t> buf = readFile("test/data/mnr2.pb");
  if (buf.empty()) TEST_IGNORE_MESSAGE("no test/data/mnr2.pb");
  Departure out[16];
  int n = 0;
  MemorySource src(buf.data(), buf.size());
  parseGtfsRt(src, buf.size(), resolve(query("mnr", "188", "3", true)), 0, out, &n, 16);
  bool found = false;
  for (int i = 0; i < n; i++)
    if (!strcmp(out[i].trip, "3278962")) {
      found = true;
      TEST_ASSERT_EQUAL(60, out[i].delaySec);
      TEST_ASSERT_FALSE(out[i].lateBy(2));  // 1 minute late: under the default 2-minute ring
      TEST_ASSERT_TRUE(out[i].lateBy(1));
    }
  TEST_ASSERT_TRUE(found);
}

// Every station and direction of a railroad decodes, and each departure's last
// stop lies in the right direction per the timetable's follow sets.
void checkAllStations(const char* agency, const char* path, int minMatched) {
  std::vector<uint8_t> buf = readFile(path);
  if (buf.empty()) TEST_IGNORE_MESSAGE("missing capture");
  const NetData& net = *agencyByKey(agency);
  int total = 0, wrongWay = 0, departures = 0;
  for (int s = 0; s < net.numStations; s++) {
    for (int dir = 0; dir < 2; dir++) {
      Departure out[8];
      int n = 0;
      MemorySource src(buf.data(), buf.size());
      GtfsRtResult r = parseGtfsRt(src, buf.size(), resolve(query(agency, net.stations[s].id, "", dir)), 0, out, &n, 8);
      TEST_ASSERT_TRUE(r.ok);
      total += r.matched;
      for (int i = 0; i < n; i++) {
        departures++;
        TEST_ASSERT_TRUE(out[i].term != 0xFF);
        if (!followsOn(net, s, out[i].term, dir)) wrongWay++;
      }
    }
  }
  printf("%s: %d station departures matched, %d listed, %d with an unexpected last stop\n", agency, total,
         departures, wrongWay);
  TEST_ASSERT_GREATER_THAN(minMatched, total);
  TEST_ASSERT_LESS_THAN(departures / 50 + 1, wrongWay);  // < 2%
}

void test_real_feed_all_mnr_stations() { checkAllStations("mnr", "test/data/mnr.pb", 500); }
void test_real_feed_all_lirr_stations() { checkAllStations("lirr", "test/data/lirr.pb", 300); }

// ---- MBTA V3 JSON ----------------------------------------------------------

void test_iso8601() {
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T09:59:40-05:00"));
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T14:59:40Z"));
  TEST_ASSERT_EQUAL_INT64(1795964380, parseIso8601("2026-11-29T10:59:40.000-04:00"));
  TEST_ASSERT_EQUAL_INT64(0, parseIso8601("soon"));
  TEST_ASSERT_EQUAL_INT64(0, parseIso8601(nullptr));
}

void test_mbta_url() {
  char url[512];
  TEST_ASSERT_TRUE(mbtaPredictionsUrl(resolve(query("mbta", "place-sstat", "CR-Kingston", false)), url, sizeof url));
  TEST_ASSERT_NOT_NULL(strstr(url, "filter%5Bstop%5D=place-sstat"));
  TEST_ASSERT_NOT_NULL(strstr(url, "filter%5Bdirection_id%5D=0"));
  TEST_ASSERT_NOT_NULL(strstr(url, "filter%5Broute%5D=CR-Kingston"));
}

void test_mbta_predictions_synthetic() {
  const char* json = R"({"data":[
    {"id":"p1","type":"prediction","attributes":{"departure_time":"2026-11-29T10:08:00-05:00","direction_id":1,
      "schedule_relationship":null,"status":"Delayed"},
     "relationships":{"route":{"data":{"id":"CR-Providence","type":"route"}},"schedule":{"data":{"id":"s1","type":"schedule"}},
      "stop":{"data":{"id":"NEC-2173-02","type":"stop"}},"trip":{"data":{"id":"t1","type":"trip"}}}},
    {"id":"p2","type":"prediction","attributes":{"departure_time":null,"direction_id":1,"status":null},
     "relationships":{"route":{"data":{"id":"CR-Providence"}},"schedule":{"data":null},"stop":{"data":null},"trip":{"data":{"id":"t2"}}}},
    {"id":"p3","type":"prediction","attributes":{"departure_time":"2026-11-29T10:20:00-05:00","direction_id":1,
      "schedule_relationship":"CANCELLED","status":null},
     "relationships":{"route":{"data":{"id":"CR-Providence"}},"schedule":{"data":null},"stop":{"data":null},"trip":{"data":{"id":"t3"}}}},
    {"id":"p4","type":"prediction","attributes":{"departure_time":"2026-11-29T10:30:00-05:00","direction_id":1,"status":"On time"},
     "relationships":{"route":{"data":{"id":"CR-Providence"}},"schedule":{"data":null},"stop":{"data":null},"trip":{"data":{"id":"t4"}}}}
  ],"included":[
    {"id":"s1","type":"schedule","attributes":{"departure_time":"2026-11-29T10:01:00-05:00"}},
    {"id":"NEC-2173-02","type":"stop","attributes":{"platform_code":"2"}},
    {"id":"t1","type":"trip","attributes":{"headsign":"South Station"}},
    {"id":"t4","type":"trip","attributes":{"headsign":"Somewhere New"}}
  ],"jsonapi":{"version":"1.0"}})";
  Departure out[8];
  int n = 0;
  MemorySource src((const uint8_t*)json, strlen(json));
  MbtaResult r = parseMbtaPredictions(src, resolve(query("mbta", "place-NEC-2173", "", true)), 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(4, r.predictions);
  TEST_ASSERT_EQUAL(2, n);  // p2 has no departure (ends here), p3 cancelled
  TEST_ASSERT_EQUAL_INT64(parseIso8601("2026-11-29T10:08:00-05:00"), out[0].dep);
  TEST_ASSERT_EQUAL(420, out[0].delaySec);
  TEST_ASSERT_TRUE(out[0].lateBy(2));
  TEST_ASSERT_EQUAL_STRING("2", out[0].track);
  TEST_ASSERT_EQUAL_STRING("Delayed", out[0].status);
  TEST_ASSERT_EQUAL_STRING("South Sta", out[0].dest);  // matched to the station table
  TEST_ASSERT_EQUAL_STRING("Providence/Stoughton", agencyByKey("mbta")->lines[out[0].line].name);
  TEST_ASSERT_EQUAL_STRING("Somewhere New", out[1].dest);  // unknown headsign kept as text
  TEST_ASSERT_EQUAL(0xFF, out[1].term);
}

void test_mbta_predictions_real() {
  struct { const char* file; const char* stop; bool inbound; } cases[] = {
      {"test/data/mbta_place-sstat_out.json", "place-sstat", false},
      {"test/data/mbta_place-NEC-2173_in.json", "place-NEC-2173", true},
      {"test/data/mbta_place-FB-0118_in.json", "place-FB-0118", true},
  };
  int total = 0;
  for (auto& c : cases) {
    std::vector<uint8_t> buf = readFile(c.file);
    if (buf.empty()) TEST_IGNORE_MESSAGE("missing MBTA capture");
    Departure out[10];
    int n = 0;
    MemorySource src(buf.data(), buf.size());
    MbtaResult r = parseMbtaPredictions(src, resolve(query("mbta", c.stop, "", c.inbound)), 0, out, &n, 10);
    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
    for (int i = 0; i < n; i++) {
      TEST_ASSERT_TRUE(out[i].dep > 1795000000);
      TEST_ASSERT_TRUE(out[i].dest[0] != 0);
      TEST_ASSERT_TRUE(out[i].line >= 0);
      if (i) TEST_ASSERT_TRUE(out[i].dep >= out[i - 1].dep);
    }
    printf("%s: %d predictions -> %d departures%s%s\n", c.stop, r.predictions, n, n ? ", first to " : "",
           n ? out[0].dest : "");
    total += n;
  }
  TEST_ASSERT_GREATER_THAN(0, total);
}

// ---- NJ Transit RailData ---------------------------------------------------

void test_njt_multipart() {
  char body[300];
  const char* names[] = {"username", "password"};
  const char* values[] = {"me", "s3cret"};
  size_t n = njtMultipart(body, sizeof body, names, values, 2);
  TEST_ASSERT_EQUAL(strlen(body), n);
  TEST_ASSERT_EQUAL_STRING("--" NJT_BOUNDARY "\r\nContent-Disposition: form-data; name=\"username\"\r\n\r\nme\r\n"
                           "--" NJT_BOUNDARY "\r\nContent-Disposition: form-data; name=\"password\"\r\n\r\ns3cret\r\n"
                           "--" NJT_BOUNDARY "--\r\n",
                           body);
  TEST_ASSERT_EQUAL(0, njtMultipart(body, 40, names, values, 2));  // doesn't fit
}

void test_njt_token() {
  char tok[64];
  const char* err = nullptr;
  TEST_ASSERT_TRUE(parseNjtToken(R"({"Authenticated":"True","UserToken":"abc123"})", tok, sizeof tok, &err));
  TEST_ASSERT_EQUAL_STRING("abc123", tok);
  TEST_ASSERT_FALSE(parseNjtToken(R"({"Authenticated":"False","UserToken":null})", tok, sizeof tok, &err));
  TEST_ASSERT_EQUAL_STRING("login refused", err);
  TEST_ASSERT_FALSE(parseNjtToken("Too many requests", tok, sizeof tok, &err));
  TEST_ASSERT_EQUAL_STRING("bad reply", err);
}

void test_njt_feed() {
  // NJ Transit trips through the same GTFS-RT decoder: Princeton Jct (125) on
  // the Northeast Corridor (route 9). NJT's direction_id 0 = toward New York.
  Pb f = feed({
      entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "9", 0),  // to NY Penn
      entity("TR1", {stu("125", 1100), stu("148", 1700)}, 0, "9", 1),  // to Trenton
      entity("NY2", {stu("125", 1200), stu("105", 4200)}, 0, "9"),     // no direction_id: from the timetable
  });
  Departure out[4];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  GtfsRtResult r = parseGtfsRt(src, f.b.size(), resolve(query("njt", "125", "9", true)), 0, out, &n, 4);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("NY1", out[0].trip);
  TEST_ASSERT_EQUAL_STRING("NY Penn", out[0].dest);
  TEST_ASSERT_EQUAL_STRING("NY2", out[1].trip);
}

// ---- providers (with recorded HTTP responses) ------------------------------

struct MockFetcher : Fetcher {
  std::vector<std::pair<std::string, std::vector<uint8_t>>> routes;  // URL substring -> body
  std::vector<std::string> urls, bodies;
  void on(const char* urlPart, std::vector<uint8_t> body) { routes.push_back({urlPart, std::move(body)}); }
  void onText(const char* urlPart, const char* text) { on(urlPart, std::vector<uint8_t>(text, text + strlen(text))); }
  int fetch(const HttpRequest& req, const Body& onBody) override {
    urls.push_back(req.url);
    bodies.push_back(req.body ? std::string(req.body, req.bodyLen) : "");
    for (auto& r : routes)
      if (strstr(req.url, r.first.c_str())) {
        if (r.second.empty()) return 404;
        MemorySource src(r.second.data(), r.second.size());
        onBody(src, (int)r.second.size());
        return 200;
      }
    return 404;
  }
};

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

void test_provider_mnr_live() {
  MockFetcher f;
  f.on("mnr%2Fgtfs-mnr", readFile("test/data/mnr.pb"));
  Departure out[8];
  int n = 0;
  LiveResult r = providerByKey("mnr")->live(Query(), CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL_UINT64(1795961462, r.feedTime);
  TEST_ASSERT_GREATER_THAN(5, n);
  TEST_ASSERT_EQUAL_STRING("GCT", out[0].dest);
}

void test_provider_njt_login_and_trips() {
  Pb trips = feed({entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "9", 0)});
  MockFetcher f;
  f.onText("getToken", R"({"Authenticated":"True","UserToken":"tok-123"})");
  f.on("getTripUpdates", trips.b);
  Provider& njt = *providerByKey("njt");
  CredValues none, login;
  TEST_ASSERT_FALSE(njt.hasLive(none));
  login.v[0] = "me";
  login.v[1] = "pw";
  TEST_ASSERT_TRUE(njt.hasLive(login));
  Departure out[4];
  int n = 0;
  LiveResult r = njt.live(query("njt", "125", "9", true), login, f, 0, out, &n, 4);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL(2, (int)f.urls.size());  // login, then trips
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"username\"\r\n\r\nme\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[1].c_str(), "tok-123"));
  // The token is reused.
  n = 0;
  njt.live(query("njt", "125", "9", true), login, f, 0, out, &n, 4);
  TEST_ASSERT_EQUAL(3, (int)f.urls.size());
}

void test_provider_mbta_bus_search_and_live() {
  MockFetcher f;
  f.on("/routes?", readFile("test/data/mbta_routes.json"));
  f.on("filter%5Broute%5D=1&filter%5Bdirection_id%5D=0&fields", readFile("test/data/mbta_stops_1_0.json"));
  f.on("filter%5Broute%5D=1&filter%5Bdirection_id%5D=1&fields", readFile("test/data/mbta_stops_1_1.json"));
  f.on("/predictions?filter%5Bstop%5D=2&filter%5Broute%5D=1", readFile("test/data/mbta_bus_pred.json"));
  Provider& p = *providerByKey("mbtabus");
  static StopChoice ch[80];
  const char* err = nullptr;
  int n = p.search("1", CredValues(), f, ch, 80, &err);
  TEST_ASSERT_EQUAL_MESSAGE(48, n, err ? err : "");  // 24 stops each way
  TEST_ASSERT_EQUAL_STRING("1", ch[0].route);
  TEST_ASSERT_EQUAL_STRING("0", ch[0].dir);
  TEST_ASSERT_EQUAL_STRING("1 to Harvard Square: Nubian", ch[0].label);
  TEST_ASSERT_EQUAL_STRING("1", ch[30].dir);
  TEST_ASSERT_FALSE(ch[0].needsOptions);

  Query q;
  strcpy(q.agency, "mbtabus");
  strcpy(q.stop, "2");
  strcpy(q.route, "1");
  strcpy(q.dir, "0");
  Departure out[8];
  int m = 0;
  LiveResult r = p.live(q, CredValues(), f, 0, out, &m, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(7, m);
  TEST_ASSERT_EQUAL_STRING("Harvard", out[0].dest);
  TEST_ASSERT_EQUAL_STRING("1", out[0].routeLabel);
  TEST_ASSERT_NOT_NULL(strstr(f.urls.back().c_str(), "filter%5Bdirection_id%5D=0"));
}

bool tflParseArrivals(ByteSource& body, const Query& q, int64_t notBefore, Departure* out, int* n, int cap);

void test_provider_tfl_search_and_options() {
  MockFetcher f;
  f.on("/StopPoint/Search/oxford%20circus", readFile("test/data/tfl_search_oxford.json"));
  f.on("/StopPoint/940GZZLUOXC/Arrivals", readFile("test/data/tfl_arr_oxc.json"));
  f.on("/StopPoint/490G000691", readFile("test/data/tfl_stop_busgroup.json"));
  Provider& p = *providerByKey("tfl");
  static StopChoice ch[40];
  const char* err = nullptr;
  int n = p.search("oxford circus", CredValues(), f, ch, 40, &err);
  TEST_ASSERT_EQUAL_MESSAGE(6, n, err ? err : "");
  TEST_ASSERT_EQUAL_STRING("940GZZLUOXC", ch[0].stop);
  TEST_ASSERT_EQUAL_STRING("Oxford Circus", ch[0].name);  // " Underground Station" dropped
  TEST_ASSERT_EQUAL_STRING("Oxford Circus (tube)", ch[0].label);
  TEST_ASSERT_TRUE(ch[0].needsOptions);

  // A Tube station: line + platform choices from the trains now running.
  static StopChoice opt[40];
  int m = p.options(ch[0], CredValues(), f, opt, 40, &err);
  TEST_ASSERT_EQUAL(7, m);  // "All" + 6 platform/line pairs in the capture
  TEST_ASSERT_EQUAL_STRING("All lines and platforms", opt[0].label);
  bool victoriaNorth = false;
  for (int i = 0; i < m; i++)
    if (!strcmp(opt[i].route, "victoria") && !strcmp(opt[i].dir, "Northbound - Platform 6")) {
      victoriaNorth = true;
      TEST_ASSERT_EQUAL_STRING("Victoria \xC2\xB7 Northbound - Platform 6", opt[i].label);
    }
  TEST_ASSERT_TRUE(victoriaNorth);

  // A bus stop pair: each side of the road.
  StopChoice group;
  strcpy(group.stop, "490G000691");
  strcpy(group.name, "Oxford Circus Station");
  m = p.options(group, CredValues(), f, opt, 40, &err);
  TEST_ASSERT_EQUAL(2, m);
  TEST_ASSERT_EQUAL_STRING("490010689KB", opt[0].stop);
  TEST_ASSERT_EQUAL_STRING("Stop OP, towards Marble Arch", opt[0].label);
  TEST_ASSERT_EQUAL_STRING("Stop OJ, towards Holborn Or King's Cross", opt[1].label);
}

void test_provider_tfl_live() {
  MockFetcher f;
  f.on("/Line/victoria/Arrivals/940GZZLUOXC", readFile("test/data/tfl_arr_oxc.json"));
  f.on("/StopPoint/490010689KB/Arrivals", readFile("test/data/tfl_arr_bus.json"));
  Provider& p = *providerByKey("tfl");
  Query q;
  strcpy(q.agency, "tfl");
  strcpy(q.stop, "940GZZLUOXC");
  strcpy(q.route, "victoria");
  strcpy(q.dir, "Northbound - Platform 6");
  Departure out[8];
  int n = 0;
  LiveResult r = p.live(q, CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(4, n);  // 4 northbound Victoria trains in the capture
  TEST_ASSERT_EQUAL_STRING("6", out[0].track);
  for (int i = 1; i < n; i++) TEST_ASSERT_TRUE(out[i].dep >= out[i - 1].dep);
  printf("Victoria northbound from Oxford Circus: to %s, %s, ...\n", out[0].dest, out[1].dest);

  Query bus;
  strcpy(bus.agency, "tfl");
  strcpy(bus.stop, "490010689KB");
  bus.route[0] = 0;  // any route (Query's defaults are Metro-North's)
  n = 0;
  r = p.live(bus, CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(8, n);  // 16 arrivals, capped
  TEST_ASSERT_EQUAL_STRING("", out[0].track);  // bus stop letters aren't tracks
  TEST_ASSERT_EQUAL_STRING("73", out[0].routeLabel);
  printf("Bus stop OP: %s to %s first\n", out[0].trip, out[0].dest);
}

// ---- timetables ------------------------------------------------------------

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
  TEST_ASSERT_EQUAL_STRING("GCT", out[0].dest);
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

// For each railroad: a station, line and direction, and where its trains should end up.
void checkSchedule(const char* agency, const char* stop, const char* route, bool inbound, const char* destA,
                   const char* destB = nullptr, const char* destC = nullptr) {
  Resolved r = resolve(query(agency, stop, route, inbound));
  TEST_ASSERT_TRUE_MESSAGE(r.ok(), stop);
  Departure out[12];
  int n = 0;
  addScheduled(r, localTime(2026, 12, 2, 6, 0), out, &n, 12);  // a Wednesday morning
  TEST_ASSERT_GREATER_THAN_MESSAGE(3, n, stop);
  for (int i = 0; i < n; i++) {
    bool ok = !strcmp(out[i].dest, destA) || (destB && !strcmp(out[i].dest, destB)) ||
              (destC && !strcmp(out[i].dest, destC));
    if (!ok) printf("%s %s: unexpected destination %s\n", agency, stop, out[i].dest);
    TEST_ASSERT_TRUE(ok);
    if (r.line >= 0) TEST_ASSERT_EQUAL(r.line, out[i].line);
  }
}

void test_schedule_each_railroad() {
  checkSchedule("mnr", "124", "4", true, "GCT", "Stamford");          // Stamford, New Canaan line, inbound
  checkSchedule("mnr", "124", "4", false, "New Canaan");              // ... outbound
  checkSchedule("lirr", "217", "7", true, "Penn", "Atlantic", "GCM");  // Woodmere (Far Rockaway): curves back
  checkSchedule("lirr", "217", "7", false, "Far Rockaway");
  checkSchedule("njt", "125", "9", true, "NY Penn", "Newark Penn");   // Princeton Jct, Northeast Corridor
  checkSchedule("njt", "125", "9", false, "Trenton");
  checkSchedule("mbta", "place-NB-0127", "", true, "Forest Hills", "South Sta");  // Needham Center
  checkSchedule("mbta", "place-NB-0127", "", false, "Needham Hts");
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
  TEST_ASSERT_EQUAL(lineIndex(njt, "10|11"), lineIndex(njt, "11"));  // merged line, either route id
  TEST_ASSERT_EQUAL_STRING("North Jersey Coast", njt.lines[lineIndex(njt, "10")].name);
  TEST_ASSERT_EQUAL(4, numAgencies());
}

// ---- settings, QR, colors --------------------------------------------------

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
  TEST_ASSERT_EQUAL_STRING("Leave now", urgencyShortMessage(11, t));
  TEST_ASSERT_EQUAL_STRING("Leave now", urgencyShortMessage(15, t));
  TEST_ASSERT_EQUAL_STRING("Get ready", urgencyShortMessage(20, t));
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
  TEST_ASSERT_EQUAL_STRING("Get ready", urgencyShortMessage(24, walk));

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

void setUp() {}
void tearDown() {}

int main() {
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
  tzset();
  UNITY_BEGIN();
  RUN_TEST(test_synthetic_feed);
  RUN_TEST(test_direction_id_wins);
  RUN_TEST(test_delay_track_status);
  RUN_TEST(test_truncated_feed);
  RUN_TEST(test_capacity_keeps_earliest);
  RUN_TEST(test_real_mnr_feed);
  RUN_TEST(test_real_mnr_delay);
  RUN_TEST(test_real_feed_all_mnr_stations);
  RUN_TEST(test_real_feed_all_lirr_stations);
  RUN_TEST(test_iso8601);
  RUN_TEST(test_mbta_url);
  RUN_TEST(test_mbta_predictions_synthetic);
  RUN_TEST(test_mbta_predictions_real);
  RUN_TEST(test_njt_multipart);
  RUN_TEST(test_njt_token);
  RUN_TEST(test_njt_feed);
  RUN_TEST(test_registry);
  RUN_TEST(test_provider_mnr_live);
  RUN_TEST(test_provider_njt_login_and_trips);
  RUN_TEST(test_provider_mbta_bus_search_and_live);
  RUN_TEST(test_provider_tfl_search_and_options);
  RUN_TEST(test_provider_tfl_live);
  RUN_TEST(test_schedule_sunday_morning);
  RUN_TEST(test_schedule_after_midnight);
  RUN_TEST(test_schedule_late_evening_rolls_to_tomorrow);
  RUN_TEST(test_schedule_past_end_uses_weekday);
  RUN_TEST(test_schedule_each_railroad);
  RUN_TEST(test_common_destinations);
  RUN_TEST(test_station_lookup);
  RUN_TEST(test_settings_form);
  RUN_TEST(test_settings_search_provider_form);
  RUN_TEST(test_wifi_qr_text);
  RUN_TEST(test_colors);
  RUN_TEST(test_late_threshold);
  return UNITY_END();
}
