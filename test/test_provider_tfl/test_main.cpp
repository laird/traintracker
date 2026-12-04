// London (TfL) provider: stop search, platform/stop options, arrivals.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "service_notes.h"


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
  TEST_ASSERT_EQUAL_HEX32(Departure::kHasColor | 0xDC241F, out[0].color);  // London bus red
  printf("Bus stop OP: %s to %s first\n", out[0].trip, out[0].dest);
}


void test_tfl_single_stop_and_hub() {
  Provider& p = *providerByKey("tfl");
  StopChoice c[40];
  const char* err = nullptr;
  MockFetcher f;
  f.on("/StopPoint/490000129D", readFile("test/data/tfl_stop_single.json"));
  f.on("/StopPoint/HUBKGX", readFile("test/data/tfl_stop_hub_kgx.json"));
  StopChoice single;
  strcpy(single.stop, "490000129D");
  strcpy(single.name, "King's Cross");
  int n = p.options(single, CredValues(), f, c, 40, &err);
  TEST_ASSERT_EQUAL(1, n);  // a single stop: itself, with its direction
  TEST_ASSERT_EQUAL_STRING("490000129D", c[0].stop);
  TEST_ASSERT_EQUAL_STRING("Stop D, towards Farringdon Or Holborn Circus", c[0].label);
  TEST_ASSERT_FALSE(c[0].needsOptions);
  StopChoice hub;
  strcpy(hub.stop, "HUBKGX");
  strcpy(hub.name, "King's Cross");
  n = p.options(hub, CredValues(), f, c, 40, &err);
  TEST_ASSERT_GREATER_THAN(5, n);
  int groups = 0, stations = 0;
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_TRUE(c[i].needsOptions);  // every hub child needs a further pick
    groups += strstr(c[i].label, "(bus stops)") != nullptr;
    stations += !strncmp(c[i].stop, "940G", 4) || !strncmp(c[i].stop, "910G", 4);
  }
  TEST_ASSERT_GREATER_THAN(0, groups);
  TEST_ASSERT_GREATER_THAN(0, stations);
}

void test_tfl_errors_and_key() {
  Provider& p = *providerByKey("tfl");
  StopChoice c[10];
  const char* err = nullptr;
  MockFetcher none;
  none.on("/StopPoint/Search/", readFile("test/data/tfl_search_nothing.json"));
  TEST_ASSERT_EQUAL(0, p.search("zzqqxx", CredValues(), none, c, 10, &err));
  TEST_ASSERT_EQUAL_STRING("nothing found", err);
  MockFetcher offline;
  offline.on("/StopPoint/Search/", {}, -1);
  TEST_ASSERT_EQUAL(0, p.search("oxford", CredValues(), offline, c, 10, &err));
  TEST_ASSERT_EQUAL_STRING("offline", err);
  // The optional app key goes on every URL.
  CredValues key;
  key.v[0] = "abc&1";
  MockFetcher f;
  f.on("/StopPoint/Search/", readFile("test/data/tfl_search_oxford.json"));
  f.on("/Arrivals", readFile("test/data/tfl_arr_oxc.json"));
  p.search("oxford", key, f, c, 10, &err);
  TEST_ASSERT_NOT_NULL(strstr(f.urls[0].c_str(), "&app_key=abc%261"));
  Departure out[4];
  int n = 0;
  p.live(query("tfl", "940GZZLUOXC", ""), key, f, 0, out, &n, 4);
  TEST_ASSERT_NOT_NULL(strstr(f.urls[1].c_str(), "/StopPoint/940GZZLUOXC/Arrivals?app_key=abc%261"));
  checkLiveErrors("tfl", query("tfl", "940GZZLUOXC", ""));
}

void test_tfl_live_all_platforms() {
  MockFetcher f;
  f.on("/StopPoint/940GZZLUOXC/Arrivals", readFile("test/data/tfl_arr_oxc.json"));
  Departure out[50];
  int n = 0;
  LiveResult r = providerByKey("tfl")->live(query("tfl", "940GZZLUOXC", ""), CredValues(), f, 0, out, &n, 50);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(40, r.seen);
  TEST_ASSERT_EQUAL(40, n);  // no filter: every train
  assertSorted(out, n);
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_NULL(strstr(out[i].dest, "Underground Station"));  // shortened
    TEST_ASSERT_TRUE(out[i].track[0] != 0);
    TEST_ASSERT_EQUAL_STRING("", out[i].routeLabel);  // trains: no route label
    TEST_ASSERT_TRUE(out[i].color & Departure::kHasColor);  // every Tube line has its color
  }
}


int tflParseLineStatus(ByteSource& body, ServiceNote* out, int cap);

// TfL's line status: recorded at night (every line "Service Closed"), and a
// day with trouble on one line.
void test_tfl_line_status() {
  ServiceNote list[4];
  std::vector<uint8_t> night = readFile("test/data/tfl_status.json");
  MemorySource src(night.data(), night.size());
  // 19 lines closed, two different reasons: duplicates merged.
  TEST_ASSERT_EQUAL(2, tflParseLineStatus(src, list, 4));
  TEST_ASSERT_EQUAL_STRING("Service Closed", list[0].title);
  const char* day = R"([
    {"id":"victoria","name":"Victoria","modeName":"tube","lineStatuses":[{"statusSeverity":3,
      "statusSeverityDescription":"Part Suspended","reason":"Victoria Line: No service between Brixton and Victoria due to a signal failure. Tickets accepted on buses."}]},
    {"id":"central","name":"Central","modeName":"tube","lineStatuses":[{"statusSeverity":10,"statusSeverityDescription":"Good Service"}]},
    {"id":"73","name":"73","modeName":"bus","lineStatuses":[{"statusSeverity":9,"statusSeverityDescription":"Minor Delays","reason":"Route 73: delays due to roadworks."}]}])";
  MemorySource src2((const uint8_t*)day, strlen(day));
  TEST_ASSERT_EQUAL(2, tflParseLineStatus(src2, list, 4));
  TEST_ASSERT_EQUAL_STRING("Part Suspended", list[0].title);  // most important first
  TEST_ASSERT_EQUAL_STRING("Victoria", list[0].line);
  TEST_ASSERT_NOT_NULL(strstr(list[0].text, "No service between Brixton and Victoria"));  // "Victoria Line: " dropped
  TEST_ASSERT_EQUAL_STRING("Minor Delays", list[1].title);
  TEST_ASSERT_EQUAL_STRING("Bus 73", list[1].line);

  // Live: the status of the lines seen in the arrivals is asked for.
  Provider& p = *providerByKey("tfl");
  p.forget();
  MockFetcher f;
  f.on("/Arrivals", readFile("test/data/tfl_arr_oxc.json"));
  f.on("/Status", text(day));
  Departure out[8];
  int n = 0;
  p.live(query("tfl", "940GZZLUOXC", "victoria"), CredValues(), f, 0, out, &n, 8);
  TEST_ASSERT_EQUAL(1, f.count("/Line/victoria/Status"));
  const ServiceNote* got;
  TEST_ASSERT_EQUAL(2, p.serviceNotes(&got));
  p.forget();
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("GMT0BST,M3.5.0/1,M10.5.0");
  UNITY_BEGIN();
  RUN_TEST(test_provider_tfl_search_and_options);
  RUN_TEST(test_provider_tfl_live);
  RUN_TEST(test_tfl_single_stop_and_hub);
  RUN_TEST(test_tfl_errors_and_key);
  RUN_TEST(test_tfl_live_all_platforms);
  RUN_TEST(test_tfl_line_status);
  return UNITY_END();
}
