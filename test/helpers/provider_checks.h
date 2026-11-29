#pragma once
// Checks every provider suite runs.
#include "helpers.h"

static void checkSchedule(const char* agency, const char* stop, const char* route, bool inbound, const char* destA,
                          const char* destB = nullptr, const char* destC = nullptr) {
  Resolved r = resolve(query(agency, stop, route, inbound));
  TEST_ASSERT_TRUE_MESSAGE(r.ok(), stop);
  Departure out[12];
  int n = 0;
  addScheduled(r, localTime(2026, 12, 2, 6, 0), out, &n, 12);  // a Wednesday morning
  TEST_ASSERT_GREATER_THAN_MESSAGE(3, n, stop);
  for (int i = 0; i < n; i++) {
    bool ok = !strcmp(out[i].dest, destA) || (destB && !strcmp(out[i].dest, destB)) || (destC && !strcmp(out[i].dest, destC));
    if (!ok) printf("%s %s: unexpected destination %s\n", agency, stop, out[i].dest);
    TEST_ASSERT_TRUE(ok);
    if (r.line >= 0) TEST_ASSERT_EQUAL(r.line, out[i].line);
  }
}

// HTTP failures and garbage come back as a failed result, never a crash or stale data.
static void checkLiveErrors(const char* agency, const Query& q, const CredValues& creds = CredValues()) {
  Provider& p = *providerByKey(agency);
  Departure out[4];
  struct { int status; const char* body; } cases[] = {{503, ""}, {-1, ""}, {200, "<html>oops</html>"}};
  for (auto& c : cases) {
    MockFetcher f;
    f.on("getToken", text(R"({"Authenticated":"True","UserToken":"t"})"));
    f.on("http", text(c.body), c.status);
    int n = 0;
    LiveResult r = p.live(q, creds, f, 0, out, &n, 4);
    TEST_ASSERT_FALSE(r.ok);
    TEST_ASSERT_NOT_NULL(r.error);
    TEST_ASSERT_EQUAL(0, n);
  }
}

// Railroad search runs on the local timetable: no network.
static void checkSearchOffline(const char* agency, const char* text, const char* name) {
  struct NoNet : Fetcher {
    int fetch(const HttpRequest&, const Body&) override { TEST_FAIL_MESSAGE("railroad search used the network"); return -1; }
  } nonet;
  StopChoice found[40];
  const char* err = nullptr;
  int n = providerByKey(agency)->search(text, CredValues(), nonet, found, 40, &err);
  bool hit = false;
  for (int i = 0; i < n; i++) hit |= !strcmp(found[i].name, name) && found[i].needsOptions;
  TEST_ASSERT_TRUE_MESSAGE(hit, name);
  TEST_ASSERT_EQUAL(0, providerByKey(agency)->search("zzqqxx", CredValues(), nonet, found, 40, &err));
  TEST_ASSERT_NOT_NULL(err);
}
