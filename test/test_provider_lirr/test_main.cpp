// LIRR provider: MTA GTFS-realtime (with direction_id), timetable search.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "service_notes.h"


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


void test_lirr_live_from_recorded_feed() {
  MockFetcher f;
  f.on("lirr%2Fgtfs-lirr", readFile("test/data/lirr.pb"));
  Departure out[8];
  int n = 0;
  LiveResult r = providerByKey("lirr")->live(query("lirr", "102", "", true), CredValues(), f, 0, out, &n, 8);  // Jamaica
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_GREATER_THAN(2, n);
  assertSorted(out, n);
  const NetData& net = *agencyByKey("lirr");
  for (int i = 0; i < n; i++)  // toward the city: ends at a city terminal
    TEST_ASSERT_LESS_THAN(net.stations[stationIndex(net, "102")].distHm, net.stations[out[i].term].distHm);
}
void test_lirr_all_stations() { checkAllStations("lirr", "test/data/lirr.pb", 300); }

void test_lirr_search_and_directions() {
  checkSearchOffline("lirr", "wood", "Woodmere");
  MockFetcher f;
  StopChoice c[40];
  int n = searchThenOptions(*providerByKey("lirr"), f, "Woodmere", "Woodmere", c, 40);
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("in", c[0].dir);
  TEST_ASSERT_NOT_NULL(strstr(c[0].label, "Penn Station"));  // the Far Rockaway branch curves, still right
  TEST_ASSERT_EQUAL_STRING("To Far Rockaway", c[1].label);
}

void test_lirr_live_errors() { checkLiveErrors("lirr", query("lirr", "102", "", true)); }

void test_lirr_schedule() {
  checkSchedule("lirr", "217", "7", true, "Penn", "Atlantic", "GCM");
  checkSchedule("lirr", "217", "7", false, "Far Rockaway");
}


static time_t gClock = 1796440000;  // 2026-12-04 21:26 EST, during the Kew Gardens work
static time_t lirrClock() { return gClock; }

void test_lirr_service_notes() {
  setProviderClock(lirrClock);
  Provider& p = *providerByKey("lirr");
  p.forget();
  MockFetcher f;
  f.on("gtfs-lirr", readFile("test/data/lirr.pb"));
  f.on("lirr-alerts", readFile("test/data/lirr_alerts.pb"));
  Departure out[4];
  int n = 0;
  p.live(query("lirr", "107", "", true), CredValues(), f, 0, out, &n, 4);
  const ServiceNote* list;
  TEST_ASSERT_EQUAL(1, p.serviceNotes(&list));
  TEST_ASSERT_EQUAL_STRING("Suspended", list[0].title);  // "No westbound service at Kew Gardens and Forest Hills; ..."
  TEST_ASSERT_NOT_NULL(strstr(list[0].text, "Kew Gardens"));
  // One train running late ("The 9:15pm train from Penn Station ... is operating 10-15 minutes late"):
  // not a note; the live data shows that train's delay.
  ServiceNote x;
  TEST_ASSERT_FALSE(noteFromText("The 9:15pm train from Penn Station to Huntington is operating 10-15 minutes late", &x));
  setProviderClock(nullptr);
  p.forget();
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_lirr_live_from_recorded_feed);
  RUN_TEST(test_lirr_all_stations);
  RUN_TEST(test_lirr_search_and_directions);
  RUN_TEST(test_lirr_live_errors);
  RUN_TEST(test_lirr_schedule);
  RUN_TEST(test_lirr_service_notes);
  return UNITY_END();
}
