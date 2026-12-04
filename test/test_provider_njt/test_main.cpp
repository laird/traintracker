// NJ Transit provider: RailData login/token, GTFS-realtime, timetable search.
#include <map>

#include "../helpers/helpers.h"
#include "../helpers/provider_checks.h"
#include "cancellations.h"
#include "njt.h"
#include "settings.h"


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
  // the Northeast Corridor (route 10). NJT's direction_id 0 = toward New York.
  Pb f = feed({
      entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "10", 0),  // to NY Penn
      entity("TR1", {stu("125", 1100), stu("148", 1700)}, 0, "10", 1),  // to Trenton
      entity("NY2", {stu("125", 1200), stu("105", 4200)}, 0, "10"),     // no direction_id: from the timetable
  });
  Departure out[4];
  int n = 0;
  MemorySource src(f.b.data(), f.b.size());
  GtfsRtResult r = parseGtfsRt(src, f.b.size(), resolve(query("njt", "125", "10", true)), 0, out, &n, 4);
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

// NJ Transit's real trip-updates feed (getTripUpdates, Dec 3 2026 21:15 EST,
// 58 trips), against the timetable: every trip on its line, the right
// direction, delays, and the tracks NJ Transit gives as stop_headsign "Track:3".
void test_njt_recorded_feed() {
  std::vector<uint8_t> pb = readFile("test/data/njt.pb");
  auto run = [&](const char* stop, const char* route, bool in, Departure* out, int cap) {
    int n = 0;
    MemorySource src(pb.data(), pb.size());
    GtfsRtResult r = parseGtfsRt(src, pb.size(), resolve(query("njt", stop, route, in)), 0, out, &n, cap);
    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
    TEST_ASSERT_EQUAL(58, r.tripsSeen);
    return n;
  };
  const NetData& net = *agencyByKey("njt");
  Departure out[16];
  // Princeton Jct., Northeast Corridor, toward New York: 3 trains.
  int n = run("125", "10", true, out, 16);
  TEST_ASSERT_EQUAL(3, n);
  assertSorted(out, n);
  TEST_ASSERT_EQUAL_STRING("1745", out[0].trip);
  TEST_ASSERT_EQUAL(84, out[0].delaySec);
  TEST_ASSERT_EQUAL_STRING("1", out[0].track);
  TEST_ASSERT_EQUAL_STRING("NY Penn", out[0].dest);
  TEST_ASSERT_EQUAL_STRING("Northeast Corridor", net.lines[out[0].line].name);
  // ... and toward Trenton: 5, all with a track.
  n = run("125", "10", false, out, 16);
  TEST_ASSERT_EQUAL(5, n);
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_EQUAL_STRING("Trenton", out[i].dest);
    TEST_ASSERT_EQUAL_STRING("4", out[i].track);
  }
  // Secaucus Lower Level: lettered tracks; Pascack Valley trains named right.
  n = run("38174", "", false, out, 16);
  TEST_ASSERT_EQUAL(7, n);
  bool pascack = false;
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_TRUE(out[i].track[0] >= 'A' && out[i].track[0] <= 'Z');
    if (!strcmp(out[i].trip, "2858")) pascack = !strcmp(net.lines[out[i].line].name, "Pascack Valley");
  }
  TEST_ASSERT_TRUE(pascack);
  // New York Penn: every train leaving maps to one of the timetable's lines.
  n = run("105", "", false, out, 16);
  TEST_ASSERT_GREATER_THAN(10, n);
  for (int i = 0; i < n; i++) TEST_ASSERT_TRUE_MESSAGE(out[i].line >= 0, out[i].trip);
}

// NJ Transit's real alerts feed (Dec 3 2026, ~9:15 pm): three cancellations,
// each worded differently, placed on the timetable.
static std::vector<Cancellation> recordedCancellations() {
  std::vector<uint8_t> pb = readFile("test/data/njt_alerts.pb");
  struct Ctx {
    std::vector<Cancellation> list;
    int alerts = 0;
  } ctx;
  MemorySource src(pb.data(), pb.size());
  const char* err = nullptr;
  bool ok = parseGtfsRtAlerts(src, pb.size(), [](const GtfsAlert& a, void* p) {
    Ctx& c = *(Ctx*)p;
    c.alerts++;
    Cancellation x;
    if (parseCancellation(a, *agencyByKey("njt"), &x)) c.list.push_back(x);
  }, &ctx, &err);
  TEST_ASSERT_TRUE_MESSAGE(ok, err ? err : "");
  TEST_ASSERT_EQUAL(3, ctx.alerts);
  return ctx.list;
}

static std::string clock(int64_t t) {
  time_t tt = (time_t)t;
  char b[32];
  strftime(b, sizeof b, "%Y-%m-%d %H:%M", localtime(&tt));
  return b;
}

// The live update also brings NJ Transit's alerts (every 2 minutes, with the
// same token), so the screen can drop cancelled trains.
void test_njt_live_brings_cancellations() {
  Provider& njt = *providerByKey("njt");
  njt.forget();
  gNow = 1796343000;  // 2026-12-03 19:10 EST
  MockFetcher f;
  f.on("getToken", text(R"({"Authenticated":"True","UserToken":"tok-9"})"));
  f.on("getTripUpdates", readFile("test/data/njt.pb"));
  f.on("getAlerts", readFile("test/data/njt_alerts.pb"));
  Departure out[8];
  int n = 0;
  CredValues c;
  c.v[0] = "alerts";
  c.v[1] = "pw";
  TEST_ASSERT_TRUE(njt.live(query("njt", "125", "10", false), c, f, 0, out, &n, 8).ok);
  const Cancellation* list;
  TEST_ASSERT_EQUAL(3, njt.cancellations(&list));
  TEST_ASSERT_EQUAL_STRING("3961", list[1].train);
  // A minute later: alerts aren't fetched again yet; two minutes: they are.
  gNow += 60;
  njt.live(query("njt", "125", "10", false), c, f, 0, out, &n, 8);
  TEST_ASSERT_EQUAL(1, f.count("getAlerts"));
  gNow += 61;
  njt.live(query("njt", "125", "10", false), c, f, 0, out, &n, 8);
  TEST_ASSERT_EQUAL(2, f.count("getAlerts"));
  // A broken alerts reply keeps the last good list.
  MockFetcher g;
  g.on("getTripUpdates", readFile("test/data/njt.pb"));
  g.on("getAlerts", text("<html>oops</html>"));
  gNow += 121;
  njt.live(query("njt", "125", "10", false), c, g, 0, out, &n, 8);
  TEST_ASSERT_EQUAL(3, njt.cancellations(&list));
  njt.forget();
}

void test_njt_cancellations_from_alerts() {
  const NetData& net = *agencyByKey("njt");
  std::vector<Cancellation> c = recordedCancellations();
  TEST_ASSERT_EQUAL(3, (int)c.size());
  // "ACRL train #4641, the 9:01 PM from Philadelphia scheduled to arrive in Atlantic City at 10:36 PM ..."
  TEST_ASSERT_EQUAL_STRING("4641", c[0].train);
  TEST_ASSERT_EQUAL_STRING("Atlantic City", net.stations[c[0].term].name);
  TEST_ASSERT_EQUAL_STRING("2026-12-03 22:36", clock(c[0].termArr).c_str());
  TEST_ASSERT_EQUAL_STRING("Atlantic City Rail", net.lines[c[0].line].name);
  TEST_ASSERT_EQUAL_STRING("signal issue", c[0].reason);  // "... due to a signal issue on the Conrail Delair bridge"
  // "NEC train #3961, the 6:37 PM departure from Penn Station New York, scheduled to arrive in Trenton at 7:58 PM ..."
  TEST_ASSERT_EQUAL_STRING("3961", c[1].train);
  TEST_ASSERT_EQUAL_STRING("Trenton Transit Center", net.stations[c[1].term].name);
  TEST_ASSERT_EQUAL_STRING("2026-12-03 19:58", clock(c[1].termArr).c_str());
  TEST_ASSERT_EQUAL_STRING("Northeast Corridor", net.lines[c[1].line].name);
  TEST_ASSERT_EQUAL_STRING("equipment availability", c[1].reason);
  // "Update :ACRL train #4634, the 8:34 PM arrival to Philadelphia 30th  St is cancelled due to signal issues ."
  TEST_ASSERT_EQUAL_STRING("4634", c[2].train);
  TEST_ASSERT_EQUAL_STRING("30th St. Phl.", net.stations[c[2].term].name);
  TEST_ASSERT_EQUAL_STRING("2026-12-03 20:34", clock(c[2].termArr).c_str());
  TEST_ASSERT_EQUAL_STRING("signal issues", c[2].reason);

  // At Princeton Jct. that evening, the timetable's train to Trenton arriving
  // 7:58 PM is train 3961: it's recognized, and the others aren't.
  Departure out[12];
  int n = 0;
  int64_t sixPm = 1796338800;  // 2026-12-03 18:00 EST
  addScheduled(resolve(query("njt", "125", "10", false)), (time_t)sixPm, out, &n, 12);
  int cancelled = 0;
  for (int i = 0; i < n; i++) {
    const Cancellation* x = findCancellation(out[i], c.data(), (int)c.size());
    if (x) {
      cancelled++;
      TEST_ASSERT_EQUAL_STRING("3961", x->train);
      TEST_ASSERT_TRUE(llabs(out[i].arr - x->termArr) <= 60);  // timetable 7:57, alert "7:58 PM"
    }
  }
  TEST_ASSERT_EQUAL(1, cancelled);

  // Worded another way: just where and when it starts. The timetable at New
  // York Penn gives the rest of the trip, so it's still recognized.
  GtfsAlert a;
  a.start = 1796340849;
  snprintf(a.routes[0], sizeof a.routes[0], "10");
  a.numRoutes = 1;
  snprintf(a.header, sizeof a.header, "NEC train #3961, the 6:37 PM departure from New York Penn Station, is canceled.");
  Cancellation y;
  TEST_ASSERT_TRUE(parseCancellation(a, net, &y));
  TEST_ASSERT_EQUAL(c[1].term, y.term);
  TEST_ASSERT_TRUE(llabs(c[1].termArr - y.termArr) <= 60);  // from the timetable: 7:57
  // Not cancellations: an alert about delays, and one about a replacement train.
  snprintf(a.header, sizeof a.header, "NEC trains are subject to 15 minute delays due to signal problems.");
  TEST_ASSERT_FALSE(parseCancellation(a, net, &y));
}

// NJ Transit renumbered its routes in Dec 2026 (the Northeast Corridor went
// from 9 to 10, and 9 became the Meadowlands line). A saved choice follows
// the line by name, so it doesn't silently switch lines.
void test_njt_renumbered_route() {
  Query q = query("njt", "125", "9", true);  // saved under the old number
  snprintf(q.routeName, sizeof q.routeName, "Northeast Corridor");
  Resolved r = resolve(q);
  TEST_ASSERT_EQUAL_STRING("Northeast Corridor", r.net->lines[r.line].name);
  // Saving from the setup page records the name.
  Settings s;
  snprintf(s.ssid, sizeof s.ssid, "home");
  s.query = query("njt", "125", "10", true);
  snprintf(s.city, sizeof s.city, "nyc");
  TEST_ASSERT_NULL(validateSettings(s));
  TEST_ASSERT_EQUAL_STRING("Northeast Corridor", s.query.routeName);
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
  LiveResult r = njt.live(query("njt", "125", "10"), CredValues(), fetch, 0, out, &n, 2);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL(0, (int)fetch.urls.size());  // no login attempted without credentials
}

// Kept across "restarts" (the device keeps these in flash).
struct MemoryStore : ProviderStore {
  std::map<std::string, std::string> kv;
  bool get(const char* k, char* out, size_t cap) override {
    auto it = kv.find(k);
    if (it == kv.end()) return false;
    snprintf(out, cap, "%s", it->second.c_str());
    return true;
  }
  void put(const char* k, const char* v) override { kv[k] = v; }
};
static MemoryStore gStore;

static const char* kTokenOk = R"({"Authenticated":"True","UserToken":"tok-123"})";
static const char* kTokenRefused = R"({"Authenticated":"False","UserToken":""})";  // as recorded 2026-12-04
static const char* kInvalidToken = R"({"errorMessage":"Invalid token."})";       // HTTP 500, as recorded

// One sequence: NJT's token is provider state, and logins are scarce
// (NJ Transit allows 10 a day per account).
void test_njt_token_lifecycle() {
  Provider& njt = *providerByKey("njt");
  setProviderStore(&gStore);
  Pb trips = feed({entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "10", 0)});
  Departure out[4];
  int n;

  // 1. Login refused: error, no trips request.
  MockFetcher refused;
  refused.on("getToken", text(kTokenRefused));
  n = 0;
  LiveResult r = njt.live(query("njt", "125", "10"), login(), refused, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("login refused", r.error);
  TEST_ASSERT_EQUAL(0, refused.count("getTripUpdates"));

  // 2. Refused (a wrong password, or an account not approved yet): the
  //    tracker never tries again by itself -- not the next minute, not days later.
  MockFetcher f;
  f.on("getToken", text(kTokenOk));
  f.on("getTripUpdates", trips.b);
  f.on("getAlerts", text("\x0a\x00"));
  for (int day = 0; day < 5; day++, gNow += 86400) {
    n = 0;
    r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
    TEST_ASSERT_FALSE(r.ok);
    TEST_ASSERT_EQUAL_STRING("login refused", r.error);
  }
  TEST_ASSERT_EQUAL(0, (int)f.urls.size());
  // ... and after a restart, still not.
  njt.forget();
  r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_EQUAL_STRING("login refused", r.error);
  TEST_ASSERT_EQUAL(0, (int)f.urls.size());

  // 3. The approval email arrives; the person presses Check login: it logs
  //    in (the login form carried the credentials), and live data follows.
  char msg[300];
  TEST_ASSERT_TRUE_MESSAGE(njt.checkLogin(login(), f, msg, sizeof msg), msg);
  n = 0;
  r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(1, n);
  TEST_ASSERT_EQUAL_STRING("NY Penn", out[0].dest);
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"username\"\r\n\r\nme\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"password\"\r\n\r\npw\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[2].c_str(), "tok-123"));  // getTripUpdates, after getAlerts

  // 4. The token is reused.
  n = 0;
  njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_EQUAL(1, f.count("getToken"));
  TEST_ASSERT_EQUAL(2, f.count("getTripUpdates"));  // (the login check used getAlerts)

  // 5. A restart (power cut, update): the stored token is used, no new login.
  njt.forget();
  n = 0;
  r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(1, f.count("getToken"));

  // 6. Network trouble or a busy server: the token is kept.
  MockFetcher flaky;
  flaky.on("getTripUpdates", {}, -1);
  r = njt.live(query("njt", "125", "10"), login(), flaky, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  flaky.routes.clear();
  flaky.on("getTripUpdates", text("Service Unavailable"), 503);
  r = njt.live(query("njt", "125", "10"), login(), flaky, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL(0, flaky.count("getToken"));

  // 7. Token rejected, as NJ Transit does it: dropped (also from flash); a new
  //    login 10 minutes after the last one.
  MockFetcher expired;
  expired.on("getTripUpdates", text(kInvalidToken), 500);
  r = njt.live(query("njt", "125", "10"), login(), expired, 0, out, &n, 4);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("token expired", r.error);
  TEST_ASSERT_EQUAL_STRING("", gStore.kv["njtToken"].c_str());
  gNow += 601;
  n = 0;
  r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(2, f.count("getToken"));
}

// However often tokens are rejected, and across restarts, the tracker never
// asks for more than 6 tokens in 24 hours (NJ Transit's limit is 10 a day).
void test_njt_daily_login_limit() {
  Provider& njt = *providerByKey("njt");
  setProviderStore(&gStore);
  gNow += 2 * 86400;  // a fresh day
  MockFetcher f;
  f.on("getToken", text(kTokenOk));
  f.on("getTripUpdates", text(kInvalidToken), 500);  // every token "expires" at once
  Departure out[4];
  int n = 0;
  const char* lastError = "";
  for (int minute = 0; minute < 24 * 60; minute++, gNow += 60) {
    if (minute % 97 == 0) njt.forget();  // restarts don't reset the count
    LiveResult r = njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4);
    lastError = r.error ? r.error : "";
  }
  TEST_ASSERT_EQUAL(6, f.count("getToken"));
  TEST_ASSERT_EQUAL_STRING("login limit", lastError);

  // Wrong user ID (the email address): NJ Transit's HTTP 500, said plainly;
  // and the failures back off.
  gNow += 2 * 86400;
  MockFetcher wrongUser;
  wrongUser.on("getToken", text(R"({"errorMessage":"Missing user account."})"), 500);
  LiveResult r = njt.live(query("njt", "125", "10"), login(), wrongUser, 0, out, &n, 4);
  TEST_ASSERT_EQUAL_STRING("unknown user ID", r.error);
  for (int minute = 0; minute <= 3 * 24 * 60; minute++, gNow += 60)
    njt.live(query("njt", "125", "10"), login(), wrongUser, 0, out, &n, 4);
  TEST_ASSERT_EQUAL(1, wrongUser.count("getToken"));  // refused: never retried by itself

  // Offline or server trouble: retried sooner (20, 40, 80 ... minutes).
  gNow += 2 * 86400;
  CredValues other;
  other.v[0] = "someone";
  other.v[1] = "pw";
  MockFetcher down;
  down.on("getToken", text("Bad Gateway"), 502);
  for (int minute = 0; minute < 120; minute++, gNow += 60)
    njt.live(query("njt", "125", "10"), other, down, 0, out, &n, 4);
  TEST_ASSERT_EQUAL(3, down.count("getToken"));  // at 0, +20 and +60 minutes

  // Fixed on the setup page (the user ID instead of the email): tried right away.
  CredValues fixed;
  fixed.v[0] = "LAIRD";
  fixed.v[1] = "pw";
  MockFetcher good;
  good.on("getToken", text(kTokenOk));
  good.on("getTripUpdates", feed({entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "10", 0)}).b);
  r = njt.live(query("njt", "125", "10"), fixed, good, 0, out, &n, 4);
  TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
  TEST_ASSERT_EQUAL(1, good.count("getToken"));
  setProviderStore(nullptr);
}

// The setup page's "Check login": one real login at most (the token is kept
// for live data), then proven with a small unlimited request (getAlerts).
void test_njt_check_login() {
  Provider& njt = *providerByKey("njt");
  setProviderStore(&gStore);
  gNow += 3 * 86400;
  njt.forget();
  gStore.kv.clear();
  char msg[512];
  TEST_ASSERT_TRUE(njt.canCheckLogin());
  MockFetcher none;
  TEST_ASSERT_FALSE(njt.checkLogin(CredValues(), none, msg, sizeof msg));
  TEST_ASSERT_NOT_NULL(strstr(msg, "user ID and password"));
  TEST_ASSERT_EQUAL(0, (int)none.urls.size());

  // Works: logs in, proves the token, and live data then uses that token.
  MockFetcher f;
  f.on("getToken", text(kTokenOk));
  f.on("getAlerts", text("\x0a\x02\x0a\x00"));
  f.on("getTripUpdates", feed({entity("NY1", {stu("125", 1000), stu("105", 4000)}, 0, "10", 0)}).b);
  TEST_ASSERT_TRUE_MESSAGE(njt.checkLogin(login(), f, msg, sizeof msg), msg);
  TEST_ASSERT_NOT_NULL(strstr(msg, "accepted"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[1].c_str(), "tok-123"));  // getAlerts with the new token
  Departure out[4];
  int n = 0;
  TEST_ASSERT_TRUE(njt.live(query("njt", "125", "10"), login(), f, 0, out, &n, 4).ok);
  TEST_ASSERT_EQUAL(1, f.count("getToken"));

  // Checking again: no new login, only the token test.
  TEST_ASSERT_TRUE(njt.checkLogin(login(), f, msg, sizeof msg));
  TEST_ASSERT_NOT_NULL(strstr(msg, "token from NJ Transit works"));
  TEST_ASSERT_EQUAL(1, f.count("getToken"));
  TEST_ASSERT_EQUAL(3, f.count("getAlerts"));  // two checks, and the live update's alerts

  // The token has expired: said so, and dropped.
  MockFetcher expired;
  expired.on("getAlerts", text(kInvalidToken), 500);
  TEST_ASSERT_FALSE(njt.checkLogin(login(), expired, msg, sizeof msg));
  TEST_ASSERT_NOT_NULL(strstr(msg, "expired"));
  TEST_ASSERT_EQUAL_STRING("", gStore.kv["njtToken"].c_str());

  // A different login (being typed on the setup page): each NJ Transit refusal in plain words.
  struct {
    const char* user;
    const char* reply;
    int status;
    const char* says;
  } cases[] = {
      {"wrongpw", R"({"Authenticated":"False","UserToken":""})", 200, "refused the user ID or password"},
      {"me@example.com", R"({"errorMessage":"Missing user account."})", 500, "not your email"},
      {"overused", R"({"errorMessage":"Daily usage limit:10. Your current daily usage: 11"})", 200, "10 logins"},
      {"overused500", R"({"errorMessage":"Daily usage limit:10. Your current daily usage: 11"})", 500, "10 logins"},
  };
  // The setup page's status line (no login spent): the refusal stays visible.
  {
    gNow += 120;
    CredValues c;
    c.v[0] = "notyet";
    c.v[1] = "pw";
    MockFetcher r;
    r.on("getToken", text(R"({"Authenticated":"False","UserToken":""})"));
    njt.checkLogin(c, r, msg, sizeof msg);
    TEST_ASSERT_EQUAL(-1, njt.loginStatus(c, msg, sizeof msg));
    TEST_ASSERT_NOT_NULL(strstr(msg, "approval email"));
    TEST_ASSERT_NOT_NULL(strstr(msg, "won't try this login again"));
    TEST_ASSERT_EQUAL(1, r.count("getToken"));
    TEST_ASSERT_NOT_NULL(strstr(njt.loginHelp(), "registration/reset"));
    TEST_ASSERT_NOT_NULL(strstr(njt.loginHelp(), "10 logins a day"));
  }
  for (auto& k : cases) {
    gNow += 86400;  // a new day each, so the tracker's own limits stay out of it
    CredValues c;
    c.v[0] = k.user;
    c.v[1] = "pw";
    MockFetcher r;
    r.on("getToken", text(k.reply), k.status);
    TEST_ASSERT_FALSE_MESSAGE(njt.checkLogin(c, r, msg, sizeof msg), k.user);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(msg, k.says), msg);
    TEST_ASSERT_EQUAL(0, r.count("getAlerts"));
  }
  setProviderStore(nullptr);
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
  checkSchedule("njt", "125", "10", true, "NY Penn", "Newark Penn");
  checkSchedule("njt", "125", "10", false, "Trenton");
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
  RUN_TEST(test_njt_recorded_feed);
  RUN_TEST(test_njt_renumbered_route);
  RUN_TEST(test_njt_cancellations_from_alerts);
  RUN_TEST(test_njt_live_brings_cancellations);
  RUN_TEST(test_njt_credentials);
  RUN_TEST(test_njt_token_lifecycle);
  RUN_TEST(test_njt_daily_login_limit);
  RUN_TEST(test_njt_check_login);
  RUN_TEST(test_njt_search_and_directions);
  RUN_TEST(test_njt_schedule);
  return UNITY_END();
}
