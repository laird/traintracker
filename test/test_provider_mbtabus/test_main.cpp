// MBTA bus & subway provider: route search, V3 predictions.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "service_notes.h"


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
  TEST_ASSERT_EQUAL_HEX32(Departure::kHasColor | 0xFFC72C, out[0].color);  // MBTA bus yellow
  std::string pred;
  for (auto& u : f.urls)
    if (strstr(u.c_str(), "/predictions")) pred = u;
  TEST_ASSERT_NOT_NULL(strstr(pred.c_str(), "filter%5Bdirection_id%5D=0"));
  // ... and the route's alerts were asked for too.
  TEST_ASSERT_EQUAL(1, f.count("/alerts?filter%5Broute%5D=1&"));
}


void test_mbtabus_search_errors() {
  Provider& p = *providerByKey("mbtabus");
  StopChoice c[10];
  const char* err = nullptr;
  MockFetcher f;
  f.on("/routes?", readFile("test/data/mbta_routes.json"));
  TEST_ASSERT_EQUAL(0, p.search("no-such-route-99", CredValues(), f, c, 10, &err));
  TEST_ASSERT_EQUAL_STRING("no such route", err);
  MockFetcher offline;
  offline.on("/routes?", {}, -1);
  TEST_ASSERT_EQUAL(0, p.search("1", CredValues(), offline, c, 10, &err));
  TEST_ASSERT_EQUAL_STRING("offline", err);
}

void test_mbtabus_search_by_name_and_cap() {
  // "Red" matches the Red Line by id; the cap is respected.
  MockFetcher f;
  f.on("/routes?", readFile("test/data/mbta_routes.json"));
  f.on("filter%5Broute%5D=Red", readFile("test/data/mbta_stops_1_0.json"));  // any stop list will do
  StopChoice c[5];
  const char* err = nullptr;
  int n = providerByKey("mbtabus")->search("red", CredValues(), f, c, 5, &err);
  TEST_ASSERT_EQUAL(5, n);
  TEST_ASSERT_EQUAL_STRING("Red", c[0].route);
  TEST_ASSERT_NOT_NULL(strstr(c[0].label, "Red Line to "));
}

void test_mbtabus_live_key_and_errors() {
  CredValues key;
  key.v[0] = "k123";
  MockFetcher f;
  f.on("predictions", readFile("test/data/mbta_bus_pred.json"));
  Departure out[8];
  int n = 0;
  LiveResult r = providerByKey("mbtabus")->live(query("mbtabus", "2", "1", true, "0"), key, f, 0, out, &n, 8);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL_STRING("x-api-key: k123", f.headers[0].c_str());
  TEST_ASSERT_NULL(strstr(f.urls[0].c_str(), "route_type"));  // buses and subway: no type filter
  assertSorted(out, n);
  // No stop yet: nothing fetched.
  MockFetcher none;
  n = 0;
  r = providerByKey("mbtabus")->live(query("mbtabus", "", "", true), CredValues(), none, 0, out, &n, 8);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL(0, (int)none.urls.size());
  checkLiveErrors("mbtabus", query("mbtabus", "2", "1", true, "0"));
}

void test_mbtabus_subway_predictions() {
  MockFetcher f;
  f.on("predictions", readFile("test/data/mbta_red_pred.json"));
  Departure out[10];
  int n = 0;
  LiveResult r = providerByKey("mbtabus")->live(query("mbtabus", "place-pktrm", "Red", true, "0"), CredValues(), f, 0, out, &n, 10);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_GREATER_THAN(5, n);  // one arrival-only prediction skipped
  TEST_ASSERT_EQUAL_STRING("Red", out[0].routeLabel);
  TEST_ASSERT_EQUAL_HEX32(Departure::kHasColor | 0xDA291C, out[0].color);
  // The recorded reply has a cancelled trip (MBTA's CANCELLED, with only a
  // scheduled time): kept and marked; the first running one goes to Ashmont.
  int firstRunning = 0, cancelled = 0;
  while (firstRunning < n && out[firstRunning].cancelled) firstRunning++;
  for (int i = 0; i < n; i++) cancelled += out[i].cancelled;
  TEST_ASSERT_GREATER_THAN(0, cancelled);
  TEST_ASSERT_EQUAL_STRING("Ashmont", out[firstRunning].dest);
}


void test_mbtabus_service_notes() {
  Provider& p = *providerByKey("mbtabus");
  p.forget();
  MockFetcher f;
  f.on("/predictions", text(R"({"data":[],"included":[]})"));
  f.on("/alerts", readFile("test/data/mbta_alerts.json"));
  Query q;
  strcpy(q.agency, "mbtabus");
  strcpy(q.stop, "1234");
  strcpy(q.route, "44");
  Departure out[4];
  int n = 0;
  p.live(q, CredValues(), f, 0, out, &n, 4);
  const ServiceNote* list;
  TEST_ASSERT_EQUAL(1, p.serviceNotes(&list));
  TEST_ASSERT_EQUAL_STRING("Delays", list[0].title);
  TEST_ASSERT_EQUAL_STRING("Route 44", list[0].line);
  TEST_ASSERT_EQUAL_STRING("Route 44 is experiencing delays of about 20 minutes due to traffic", list[0].text);
  p.forget();
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_provider_mbta_bus_search_and_live);
  RUN_TEST(test_mbtabus_search_errors);
  RUN_TEST(test_mbtabus_search_by_name_and_cap);
  RUN_TEST(test_mbtabus_live_key_and_errors);
  RUN_TEST(test_mbtabus_subway_predictions);
  RUN_TEST(test_mbtabus_service_notes);
  return UNITY_END();
}
