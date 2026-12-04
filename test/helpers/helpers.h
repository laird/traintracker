#pragma once
// Shared by the test suites (test/test_*/): a protobuf writer for synthetic
// GTFS-realtime feeds, a Fetcher that replays recorded responses, and small
// conveniences. Header-only: each suite is its own program.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unity.h>

#include <string>
#include <utility>
#include <vector>

#include "gtfs_rt.h"
#include "network.h"
#include "provider.h"

// ---- synthetic GTFS-realtime -------------------------------------------------

struct Pb {
  std::vector<uint8_t> b;
  void varint(uint64_t v) {
    while (v >= 0x80) {
      b.push_back((uint8_t)(v | 0x80));
      v >>= 7;
    }
    b.push_back((uint8_t)v);
  }
  void key(uint32_t f, uint32_t w) { varint((uint64_t)f << 3 | w); }
  void u(uint32_t f, uint64_t v) {
    key(f, 0);
    varint(v);
  }
  void s(uint32_t f, const char* str) {
    key(f, 2);
    varint(strlen(str));
    b.insert(b.end(), str, str + strlen(str));
  }
  void m(uint32_t f, const Pb& sub) {
    key(f, 2);
    varint(sub.b.size());
    b.insert(b.end(), sub.b.begin(), sub.b.end());
  }
};

// One stop of a trip; rel 1 = skipped; track/status = MTA railroad extension.
inline Pb stu(const char* stop, uint64_t t, uint64_t rel = 0, int delay = 0, const char* track = nullptr,
              const char* status = nullptr) {
  Pb ev;
  if (delay) ev.u(1, (uint64_t)(int64_t)delay);
  ev.u(2, t);
  Pb p;
  p.m(2, ev);
  p.m(3, ev);
  p.s(4, stop);
  if (rel) p.u(5, rel);
  if (track || status) {  // sent twice, like the real MTA feed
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

// A trip: tripRel 3 = canceled; dir = direction_id (-1: not sent).
inline Pb entity(const char* trip, std::vector<Pb> stops, uint64_t tripRel = 0, const char* route = "1",
                 int dir = -1) {
  Pb td;
  td.s(1, trip);
  td.s(5, route);
  if (tripRel) td.u(4, tripRel);
  if (dir >= 0) td.u(6, dir);
  Pb tu;
  for (auto& s : stops) tu.m(2, s);  // stop_time_updates before the trip: order must not matter
  tu.m(1, td);
  Pb e;
  e.s(1, trip);
  e.m(3, tu);
  return e;
}

inline Pb feed(std::vector<Pb> entities, uint64_t timestamp = 1700000000) {
  Pb h;
  h.s(1, "2.0");
  h.u(3, timestamp);
  Pb f;
  f.m(1, h);
  for (auto& e : entities) f.m(2, e);
  return f;
}

// ---- recorded responses --------------------------------------------------------

inline std::vector<uint8_t> readFile(const char* path) {
  std::vector<uint8_t> buf;
  FILE* fp = fopen(path, "rb");
  if (!fp) return buf;
  buf.resize(1 << 21);
  buf.resize(fread(buf.data(), 1, buf.size(), fp));
  fclose(fp);
  return buf;
}

inline std::vector<uint8_t> text(const char* s) { return std::vector<uint8_t>(s, s + strlen(s)); }

// Replays responses by URL substring (first match wins). Unmatched: 404.
// status < 0 entries simulate a network failure.
struct MockFetcher : Fetcher {
  struct Route {
    std::string part;
    std::vector<uint8_t> body;
    int status;
  };
  std::vector<Route> routes;
  std::vector<std::string> urls, bodies, headers;
  void on(const char* urlPart, std::vector<uint8_t> body, int status = 200) {
    routes.push_back({urlPart, std::move(body), status});
  }
  int fetch(const HttpRequest& req, const Body& onBody) override {
    urls.push_back(req.url);
    bodies.push_back(req.body ? std::string(req.body, req.bodyLen) : "");
    headers.push_back(req.headerName ? std::string(req.headerName) + ": " + req.headerValue : "");
    for (auto& r : routes)
      if (strstr(req.url, r.part.c_str())) {
        if (req.status) *req.status = r.status;
        if (r.status != 200 && !(req.errorBody && r.status > 0)) return r.status;
        MemorySource src(r.body.data(), r.body.size());
        onBody(src, (int)r.body.size());
        return r.status;
      }
    return 404;
  }
  int count(const char* part) const {
    int n = 0;
    for (auto& u : urls) n += strstr(u.c_str(), part) != nullptr;
    return n;
  }
};

// ---- queries and time ----------------------------------------------------------

inline Query query(const char* agency, const char* stop, const char* route, bool inbound = true,
                   const char* dir = "") {
  Query q;
  strncpy(q.agency, agency, sizeof q.agency - 1);
  strncpy(q.stop, stop, sizeof q.stop - 1);
  strncpy(q.route, route, sizeof q.route - 1);
  strncpy(q.dir, dir, sizeof q.dir - 1);
  q.inbound = inbound;
  return q;
}

inline time_t localTime(int y, int mo, int d, int h, int mi) {
  struct tm t = {};
  t.tm_year = y - 1900;
  t.tm_mon = mo - 1;
  t.tm_mday = d;
  t.tm_hour = h;
  t.tm_min = mi;
  t.tm_isdst = -1;
  return mktime(&t);
}

inline void useTimeZone(const char* tz) {
  setenv("TZ", tz, 1);
  tzset();
}

// Search, then options of the first result whose name matches; returns how many choices.
inline int searchThenOptions(Provider& p, MockFetcher& f, const char* text, const char* name, StopChoice* out,
                             int cap) {
  static StopChoice found[100];
  const char* err = nullptr;
  int n = p.search(text, CredValues(), f, found, 100, &err);
  for (int i = 0; i < n; i++)
    if (!strcmp(found[i].name, name)) return p.options(found[i], CredValues(), f, out, cap, &err);
  return -1;
}

// Every departure list is sorted and in the future of `after`.
inline void assertSorted(const Departure* d, int n, int64_t after = 0) {
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_TRUE(d[i].dep >= after);
    if (i) TEST_ASSERT_TRUE(d[i].dep >= d[i - 1].dep);
  }
}
