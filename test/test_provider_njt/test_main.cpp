// NJ Transit provider: RailData login/token, GTFS-realtime, timetable search.
#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "njt.h"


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


static time_t gNow = 1800000000;
static time_t fakeClock() { return gNow; }

static CredValues login() {
  CredValues c;
  c.v[0] = "me";
  c.v[1] = "pw";
  return c;
}

void test_njt_credentials() {
  Provider& njt = *providerByKey("njt");
  const CredField* f;
  TEST_ASSERT_EQUAL(2, njt.credFields(&f));
  TEST_ASSERT_TRUE(f[0].required && f[1].required && f[1].secret && !f[0].secret);
  TEST_ASSERT_FALSE(njt.hasLive(CredValues()));
  CredValues half;
  half.v[0] = "me";
  TEST_ASSERT_FALSE(njt.hasLive(half));
  TEST_ASSERT_TRUE(njt.hasLive(login()));
  Departure out[2];
  int n = 0;
  MockFetcher fetch;
  LiveResult r = njt.live(query("njt", "125", "9"), CredValues(), fetch, 0, out, &n, 2);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL(0, (int)fetch.urls.size());  // no login attempted without credentials
}

// One sequence: NJT's token is provider state, and logins are rate limited.
void test_njt_token_lifecycle() {
  Provider& njt = *providerByKey("njt");
  Pb trips = feed({entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "9", 0)});
  Departure out[4];
  int n;

  // 1. Login refused: error, no trips request.
  MockFetcher refused;
  refused.on("getToken", text(R"({"Authenticated":"False","UserToken":""})"));  // as recorded 2026-12-04
  n = 0;
  LiveResult r = njt.live(query("njt", "125", "9"), login(), refused, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("login refused", r.error);
  TEST_ASSERT_EQUAL(0, refused.count("getTripUpdates"));

  // 2. Within 10 minutes: no new login attempt (NJ Transit rate-limits tokens).
  gNow += 60;
  MockFetcher f;
  f.on("getToken", text(R"({"Authenticated":"True","UserToken":"tok-123"})"));
  f.on("getTripUpdates", trips.b);
  n = 0;
  r = njt.live(query("njt", "125", "9"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("login wait", r.error);
  TEST_ASSERT_EQUAL(0, (int)f.urls.size());

  // 3. Later: logs in, fetches, and the login form carried the credentials.
  gNow += 600;
  n = 0;
  r = njt.live(query("njt", "125", "9"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("NY Penn", out[0].dest);
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"username\"\r\n\r\nme\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"password\"\r\n\r\npw\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[1].c_str(), "tok-123"));

  // 4. The token is reused.
  n = 0;
  njt.live(query("njt", "125", "9"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_EQUAL(1, f.count("getToken"));
  TEST_ASSERT_EQUAL(2, f.count("getTripUpdates"));

  // 5. Network trouble or a busy server: the token is kept (no new login).
  MockFetcher flaky;
  flaky.on("getTripUpdates", {}, -1);
  n = 0;
  r = njt.live(query("njt", "125", "9"), login(), flaky, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  flaky.routes.clear();
  flaky.on("getTripUpdates", text("Service Unavailable"), 503);
  r = njt.live(query("njt", "125", "9"), login(), flaky, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL(0, flaky.count("getToken"));
  n = 0;
  r = njt.live(query("njt", "125", "9"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(1, f.count("getToken"));

  // 6. Token rejected, exactly as NJ Transit does it (recorded 2026-12-04):
  //    HTTP 500 {"errorMessage":"Invalid token."}. Dropped; log in again next time.
  MockFetcher expired;
  expired.on("getTripUpdates", text(R"({"errorMessage":"Invalid token."})"), 500);
  n = 0;
  r = njt.live(query("njt", "125", "9"), login(), expired, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("token expired", r.error);
  gNow += 601;
  r = njt.live(query("njt", "125", "9"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(2, f.count("getToken"));
}

void test_njt_search_and_directions() {
  checkSearchOffline("njt", "princeton", "Princeton Jct.");
  MockFetcher f;
  StopChoice c[40];
  int n = searchThenOptions(*providerByKey("njt"), f, "Princeton", "Princeton Jct.", c, 40);
  TEST_ASSERT_GREATER_THAN(1, n);
  bool toNy = false;
  for (int i = 0; i < n; i++) toNy |= !strcmp(c[i].dir, "in") && strstr(c[i].label, "New York Penn Station");
  TEST_ASSERT_TRUE(toNy);
}

void test_njt_schedule() {
  checkSchedule("njt", "125", "9", true, "NY Penn", "Newark Penn");
  checkSchedule("njt", "125", "9", false, "Trenton");
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  setProviderClock(fakeClock);
  UNITY_BEGIN();
  RUN_TEST(test_njt_multipart);
  RUN_TEST(test_njt_token);
  RUN_TEST(test_njt_feed);
  RUN_TEST(test_njt_credentials);
  RUN_TEST(test_njt_token_lifecycle);
  RUN_TEST(test_njt_search_and_directions);
  RUN_TEST(test_njt_schedule);
  return UNITY_END();
}
