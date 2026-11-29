// Metro-North provider: MTA GTFS-realtime, timetable search and directions.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"



static Resolved irvingtonIn() { return resolve(Query()); }  // defaults: Metro-North, Irvington, Hudson, toward NYC
static const NetData& mnr() { return *agencyByKey("mnr"); }
static const char* stationName(const NetData& net, int i) { return i >= 0 && i < net.numStations ? net.stations[i].name : "?"; }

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


void test_mnr_live_from_recorded_feed() {
  MockFetcher f;
  f.on("mnr%2Fgtfs-mnr", readFile("test/data/mnr.pb"));
  Departure out[8];
  int n = 0;
  LiveResult r = providerByKey("mnr")->live(Query(), CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL_UINT64(1795961462, r.feedTime);
  TEST_ASSERT_GREATER_THAN(5, n);
  TEST_ASSERT_EQUAL_STRING("GCT", out[0].dest);
  TEST_ASSERT_EQUAL_STRING("4", out[0].track);
  assertSorted(out, n);
}
void test_mnr_all_stations() { checkAllStations("mnr", "test/data/mnr.pb", 500); }


void test_mnr_search_and_directions() {
  checkSearchOffline("mnr", "irv", "Irvington");
  MockFetcher f;
  StopChoice c[40];
  int n = searchThenOptions(*providerByKey("mnr"), f, "Irvington", "Irvington", c, 40);
  TEST_ASSERT_EQUAL(2, n);  // one line here: just the two directions
  TEST_ASSERT_EQUAL_STRING("To Grand Central", c[0].label);
  TEST_ASSERT_EQUAL_STRING("in", c[0].dir);
  TEST_ASSERT_EQUAL_STRING("To Croton-Harmon, Poughkeepsie", c[1].label);
  TEST_ASSERT_EQUAL_STRING("out", c[1].dir);
  // Grand Central: every line, outbound only (nothing goes "toward" the hub from the hub).
  n = searchThenOptions(*providerByKey("mnr"), f, "Grand Central", "Grand Central", c, 40);
  TEST_ASSERT_GREATER_THAN(4, n);
  for (int i = 0; i < n; i++) TEST_ASSERT_EQUAL_STRING("out", c[i].dir);
  TEST_ASSERT_EQUAL_STRING("", c[0].route);  // "any line" first
  TEST_ASSERT_NOT_NULL(strstr(c[1].label, " line: to "));
  TEST_ASSERT_EQUAL(0, (int)f.urls.size());
}

void test_mnr_live_errors() { checkLiveErrors("mnr", Query()); }

void test_mnr_schedule() {
  checkSchedule("mnr", "124", "4", true, "GCT", "Stamford");  // Stamford, New Canaan line
  checkSchedule("mnr", "124", "4", false, "New Canaan");
  checkSchedule("mnr", "25", "1", true, "GCT");
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_real_mnr_feed);
  RUN_TEST(test_real_mnr_delay);
  RUN_TEST(test_mnr_live_from_recorded_feed);
  RUN_TEST(test_mnr_all_stations);
  RUN_TEST(test_mnr_search_and_directions);
  RUN_TEST(test_mnr_live_errors);
  RUN_TEST(test_mnr_schedule);
  return UNITY_END();
}
