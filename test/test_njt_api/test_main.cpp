// NJ Transit's four developer APIs through njt_api.h: the catalogue of calls,
// a login per API (each its own token), fields sent as NJ Transit expects,
// and an expired token told apart from other errors.
#include <map>

#include "../helpers/helpers.h"
#include "njt_api.h"

static time_t gNow = 1800000000;
static time_t fakeClock() { return gNow; }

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

static CredValues login() {
  CredValues c;
  c.v[0] = "LAIRD";
  c.v[1] = "pw";
  return c;
}
static Fetcher::Body ignore() {
  return [](ByteSource& s, int) {
    while (s.read() >= 0) {
    }
    return true;
  };
}

// Every call on NJ Transit's Swagger pages (Dec 2026), except the bus
// operator console, which the tracker must never touch.
void test_catalogue() {
  int per[kNumNjtApis] = {};
  for (int i = 0; i < njtNumEndpoints(); i++) {
    const NjtEndpoint& e = njtEndpointAt(i);
    per[e.api]++;
    TEST_ASSERT_TRUE(e.about && *e.about);
    TEST_ASSERT_NULL(strstr(e.name, "depart"));
    TEST_ASSERT_NULL(strstr(e.name, "cancel"));
  }
  TEST_ASSERT_EQUAL(8, per[kNjtRailData]);  // getToken + these 8
  TEST_ASSERT_EQUAL(5, per[kNjtRailGtfs]);
  TEST_ASSERT_EQUAL(11, per[kNjtBusData]);  // authenticateUser + these 11
  TEST_ASSERT_EQUAL(4, per[kNjtBusGtfs]);
  TEST_ASSERT_EQUAL_STRING("station,line", njtEndpoint(kNjtRailData, "getTrainSchedule19Rec")->fields);
  TEST_ASSERT_TRUE(njtEndpoint(kNjtRailGtfs, "getTripUpdates")->binary);
  TEST_ASSERT_NULL(njtEndpoint(kNjtBusData, "getTripUpdates"));
  TEST_ASSERT_EQUAL_STRING("https://raildata.njtransit.com/api/TrainData/", njtApiBase(kNjtRailData));
  TEST_ASSERT_EQUAL_STRING("https://pcsdata.njtransit.com/api/BUSDV2/", njtApiBase(kNjtBusData));
  TEST_ASSERT_EQUAL_STRING("authenticateUser", njtLoginCall(kNjtBusGtfs));
  NjtApi a;
  TEST_ASSERT_TRUE(njtApiByKey("bus", &a));
  TEST_ASSERT_EQUAL(kNjtBusData, a);
  TEST_ASSERT_FALSE(njtApiByKey("console", &a));
}

// A RailData departure board: login, then the call with its fields.
void test_raildata_call() {
  MemoryStore store;
  setProviderStore(&store);
  NjtSession rail(kNjtRailData);
  MockFetcher f;
  f.on("TrainData/getToken", text(R"({"Authenticated":"True","UserToken":"rd-tok"})"));
  f.on("TrainData/getTrainSchedule19Rec", text(R"({"STATION_2CHAR":"PJ","ITEMS":[{"TRAIN_ID":"3861","TRACK":"1"}]})"));
  std::string got;
  NjtField fields[] = {{"station", "PJ"}, {"line", ""}};
  const char* err = nullptr;
  int status = rail.call("getTrainSchedule19Rec", fields, 2, login(), f,
                         [&](ByteSource& s, int) {
                           int c;
                           while ((c = s.read()) >= 0) got += (char)c;
                           return true;
                         },
                         &err);
  TEST_ASSERT_EQUAL(200, status);
  TEST_ASSERT_NOT_NULL(strstr(got.c_str(), "3861"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies[0].c_str(), "name=\"username\"\r\n\r\nLAIRD\r\n"));
  const std::string& call = f.bodies[1];
  TEST_ASSERT_NOT_NULL(strstr(call.c_str(), "name=\"token\"\r\n\r\nrd-tok\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(call.c_str(), "name=\"station\"\r\n\r\nPJ\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(call.c_str(), "name=\"line\"\r\n\r\n\r\n"));
  // Kept across a restart, under this API's own name.
  TEST_ASSERT_EQUAL_STRING("rd-tok", store.kv["njtRdToken"].c_str());
  setProviderStore(nullptr);
}

// Each API logs in separately (its own token, its own login call); the bus
// API's expired-token message reads differently and is still recognized.
void test_separate_tokens_and_bus() {
  setProviderClock(fakeClock);
  MemoryStore store;
  setProviderStore(&store);
  NjtSession rail(kNjtRailGtfs), bus(kNjtBusData);
  MockFetcher f;
  f.on("GTFSRT/getToken", text(R"({"Authenticated":"True","UserToken":"rail-tok"})"));
  f.on("BUSDV2/authenticateUser", text(R"({"Authenticated":"True","UserToken":"bus-tok"})"));
  f.on("GTFSRT/getAlerts", text("\x0a\x00"));
  f.on("BUSDV2/getBusRoutes", text(R"([{"BusRouteID":"158","BusRouteDescription":"Fort Lee"}])"));
  const char* err = nullptr;
  TEST_ASSERT_EQUAL(200, rail.call("getAlerts", nullptr, 0, login(), f, ignore(), &err));
  NjtField mode[] = {{"mode", "BUS"}};
  TEST_ASSERT_EQUAL(200, bus.call("getBusRoutes", mode, 1, login(), f, ignore(), &err));
  TEST_ASSERT_EQUAL(1, f.count("GTFSRT/getToken"));
  TEST_ASSERT_EQUAL(1, f.count("BUSDV2/authenticateUser"));
  TEST_ASSERT_NOT_NULL(strstr(f.bodies.back().c_str(), "bus-tok"));
  TEST_ASSERT_EQUAL_STRING("rail-tok", store.kv["njtToken"].c_str());
  TEST_ASSERT_EQUAL_STRING("bus-tok", store.kv["njtBusToken"].c_str());

  // The bus API's "Invalid Token.  Please authenticate user." (HTTP 500): dropped.
  MockFetcher expired;
  expired.on("BUSDV2/getBusRoutes", text(R"({"errorMessage":"Invalid Token.  Please authenticate user."})"), 500);
  TEST_ASSERT_EQUAL(500, bus.call("getBusRoutes", mode, 1, login(), expired, ignore(), &err));
  TEST_ASSERT_EQUAL_STRING("token expired", err);
  TEST_ASSERT_FALSE(bus.hasToken());
  TEST_ASSERT_TRUE(rail.hasToken());  // the other API's token is untouched

  // A different error (say a bad field) keeps the token: logins are scarce.
  MockFetcher badField;
  badField.on("GTFSRT/getAlerts", text(R"({"errorMessage":"Something else went wrong."})"), 500);
  rail.call("getAlerts", nullptr, 0, login(), badField, ignore(), &err);
  TEST_ASSERT_EQUAL_STRING("HTTP error", err);
  TEST_ASSERT_TRUE(rail.hasToken());

  // NJ Transit's own daily limit: no more tries until after midnight.
  NjtSession gtfsBus(kNjtBusGtfs);
  MockFetcher limited;
  limited.on("GTFS/authenticateUser", text(R"({"errorMessage":"Daily usage limit:10. Your current daily usage: 11"})"));
  gtfsBus.call("getAlerts", nullptr, 0, login(), limited, ignore(), &err);
  TEST_ASSERT_EQUAL_STRING("daily limit", err);
  TEST_ASSERT_FALSE(gtfsBus.ensureToken(login(), limited, &err, true));  // not even when asked
  TEST_ASSERT_EQUAL_STRING("daily limit", err);
  TEST_ASSERT_EQUAL(1, limited.count("authenticateUser"));
  struct tm next;
  time_t at = gtfsBus.nextLogin();
  localtime_r(&at, &next);
  TEST_ASSERT_EQUAL(0, next.tm_hour);  // just after midnight
  setProviderStore(nullptr);
}

void setUp() {}
void tearDown() {}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  setProviderClock(fakeClock);
  UNITY_BEGIN();
  RUN_TEST(test_catalogue);
  RUN_TEST(test_raildata_call);
  RUN_TEST(test_separate_tokens_and_bus);
  return UNITY_END();
}
