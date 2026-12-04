// MBTA Commuter Rail provider: V3 predictions, timetable search.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "service_notes.h"
#include "mbta_v3.h"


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
  TEST_ASSERT_EQUAL(3, n);  // p2 has no departure (ends here); p3 cancelled: kept, marked
  TEST_ASSERT_TRUE(out[1].cancelled);
  TEST_ASSERT_EQUAL_INT64(parseIso8601("2026-11-29T10:20:00-05:00"), out[1].dep);
  TEST_ASSERT_EQUAL_INT64(parseIso8601("2026-11-29T10:08:00-05:00"), out[0].dep);
  TEST_ASSERT_EQUAL(420, out[0].delaySec);
  TEST_ASSERT_TRUE(out[0].lateBy(2));
  TEST_ASSERT_EQUAL_STRING("2", out[0].track);
  TEST_ASSERT_EQUAL_STRING("Delayed", out[0].status);
  TEST_ASSERT_EQUAL_STRING("South Sta", out[0].dest);  // matched to the station table
  TEST_ASSERT_EQUAL_STRING("Providence/Stoughton", agencyByKey("mbta")->lines[out[0].line].name);
  TEST_ASSERT_EQUAL_STRING("Somewhere New", out[2].dest);  // unknown headsign kept as text
  TEST_ASSERT_EQUAL(0xFF, out[2].term);
  TEST_ASSERT_FALSE(out[2].cancelled);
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


void test_mbta_provider_live() {
  MockFetcher f;
  f.on("filter%5Bstop%5D=place-sstat", readFile("test/data/mbta_place-sstat_out.json"));
  Departure out[8];
  int n = 0;
  LiveResult r = providerByKey("mbta")->live(query("mbta", "place-sstat", "", false), CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("Kingston", out[0].dest);
  TEST_ASSERT_EQUAL_STRING("12", out[0].track);
  TEST_ASSERT_NOT_NULL(strstr(f.urls[0].c_str(), "filter%5Broute_type%5D=2"));  // commuter rail only
  TEST_ASSERT_EQUAL_STRING("", f.headers[0].c_str());                          // no key: no header
}

void test_mbta_api_key_and_errors() {
  CredValues key;
  key.v[0] = "k123";
  MockFetcher f;
  f.on("predictions", readFile("test/data/mbta_place-sstat_out.json"));
  Departure out[4];
  int n = 0;
  providerByKey("mbta")->live(query("mbta", "place-sstat", "", false), key, f, 0, out, &n, 4);
  TEST_ASSERT_EQUAL_STRING("x-api-key: k123", f.headers[0].c_str());
  // The API's own error document (HTTP 200 with "errors") is a failure.
  MockFetcher e;
  e.on("predictions", readFile("test/data/mbta_error.json"));
  n = 0;
  LiveResult r = providerByKey("mbta")->live(query("mbta", "place-sstat", "", false), CredValues(), e, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("API error", r.error);
  checkLiveErrors("mbta", query("mbta", "place-sstat", "", false));
}

void test_mbta_search_and_directions() {
  checkSearchOffline("mbta", "needham c", "Needham Center");
  MockFetcher f;
  StopChoice c[40];
  int n = searchThenOptions(*providerByKey("mbta"), f, "Needham Center", "Needham Center", c, 40);
  TEST_ASSERT_EQUAL(2, n);
  TEST_ASSERT_EQUAL_STRING("in", c[0].dir);
  TEST_ASSERT_NOT_NULL(strstr(c[0].label, "South Station"));
  TEST_ASSERT_EQUAL_STRING("To Needham Heights", c[1].label);
}

void test_mbta_schedule() {
  checkSchedule("mbta", "place-NB-0127", "", true, "Forest Hills", "South Sta");
  checkSchedule("mbta", "place-NB-0127", "", false, "Needham Hts");
}


// The MBTA's alerts (recorded Dec 3 2026): the Worcester line shuttle at
// Wellesley Square; Lowell line delays at Wilmington; one-train delays and
// platform notices are left out.
void test_mbta_service_notes() {
  Provider& p = *providerByKey("mbta");
  auto notesAt = [&](const char* stop, const char* route, const ServiceNote** list) {
    p.forget();
    MockFetcher f;
    f.on("/predictions", text(R"({"data":[],"included":[]})"));
    f.on("/alerts", readFile("test/data/mbta_alerts.json"));
    Departure out[4];
    int n = 0;
    p.live(query("mbta", stop, route, true), CredValues(), f, 0, out, &n, 4);
    return p.serviceNotes(list);
  };
  const ServiceNote* list;
  TEST_ASSERT_EQUAL(1, notesAt("place-WML-0147", "CR-Worcester", &list));
  TEST_ASSERT_EQUAL_STRING("Buses", list[0].title);
  TEST_ASSERT_EQUAL_STRING("Framingham/Worcester line", list[0].line);
  TEST_ASSERT_NOT_NULL(strstr(list[0].text, "replaced by shuttle bus"));  // (the long header, shortened)
  // Ashland is beyond Framingham: the shuttle doesn't concern it.
  TEST_ASSERT_EQUAL(0, notesAt("place-WML-0252", "CR-Worcester", &list));
  TEST_ASSERT_EQUAL(1, notesAt("place-NHRML-0152", "CR-Lowell", &list));
  TEST_ASSERT_EQUAL_STRING("Delays", list[0].title);
  TEST_ASSERT_NOT_NULL(strstr(list[0].text, "significant delays"));
  setProviderClock(nullptr);
  p.forget();
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_mbta_url);
  RUN_TEST(test_mbta_predictions_synthetic);
  RUN_TEST(test_mbta_predictions_real);
  RUN_TEST(test_mbta_provider_live);
  RUN_TEST(test_mbta_api_key_and_errors);
  RUN_TEST(test_mbta_search_and_directions);
  RUN_TEST(test_mbta_schedule);
  RUN_TEST(test_mbta_service_notes);
  return UNITY_END();
}
