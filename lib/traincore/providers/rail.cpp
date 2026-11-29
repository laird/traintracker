// Commuter railroads with built-in timetables: Metro-North, LIRR (MTA
// GTFS-realtime), NJ Transit (RailData GTFS-realtime, user login) and MBTA
// Commuter Rail (V3 API).
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../mbta_v3.h"
#include "../njt.h"
#include "providers.h"

namespace {

// Base for railroads whose stations and schedule are in data/<key>.h.
class TimetableRail : public Provider {
 public:
  TimetableRail(const char* key, const char* city) : key_(key), city_(city) {}
  const char* key() const override { return key_; }
  const char* name() const override { return net().name; }
  const char* cityKey() const override { return city_; }
  const NetData* timetable() const override { return &net(); }

 protected:
  const NetData& net() const { return *agencyByKey(key_); }

 private:
  const char* key_;
  const char* city_;
};

// GTFS-realtime TripUpdates for the whole railroad, filtered on the device.
LiveResult fetchGtfsRt(Fetcher& f, HttpRequest& req, const Query& q, int64_t notBefore, Departure* out, int* n,
                       int cap) {
  LiveResult res;
  Resolved r = resolve(q);
  if (!r.ok()) {
    res.error = "bad station";
    return res;
  }
  int status = f.fetch(req, [&](ByteSource& body, int length) {
    GtfsRtResult g = parseGtfsRt(body, length > 0 ? (uint32_t)length : 0, r, notBefore, out, n, cap);
    res.ok = g.ok;
    res.error = g.error;
    res.feedTime = g.feedTimestamp;
    res.seen = g.tripsSeen;
    return g.ok;
  });
  if (status != 200 && !res.error) res.error = status < 0 ? "network error" : "HTTP error";
  return res;
}

class MtaRail : public TimetableRail {
 public:
  MtaRail(const char* key, const char* url) : TimetableRail(key, "nyc"), url_(url) {}
  LiveResult live(const Query& q, const CredValues&, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s", url_);
    return fetchGtfsRt(f, req, q, notBefore, out, n, cap);
  }

 private:
  const char* url_;
};

// NJ Transit: each user's own RailData login (their terms forbid sharing one).
const CredField kNjtFields[] = {
    {"njtUser", "NJ Transit API user name", false, true},
    {"njtPass", "NJ Transit API password", true, true},
};

class NjTransit : public TimetableRail {
 public:
  NjTransit() : TimetableRail("njt", "nyc") {}
  int credFields(const CredField** out) const override {
    *out = kNjtFields;
    return 2;
  }
  bool hasLive(const CredValues& c) const override { return c[0][0] && c[1][0]; }

  LiveResult live(const Query& q, const CredValues& c, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    LiveResult res;
    if (!hasLive(c)) {
      res.error = "no login";
      return res;
    }
    if (!token_[0] && !login(c, f, &res.error)) return res;
    static char body[300];
    const char* names[] = {"token"};
    const char* values[] = {token_};
    HttpRequest req;
    snprintf(req.url, sizeof req.url, NJT_HOST NJT_TRIPS_PATH);
    req.method = "POST";
    req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
    req.body = body;
    req.bodyLen = njtMultipart(body, sizeof body, names, values, 1);
    res = fetchGtfsRt(f, req, q, notBefore, out, n, cap);
    if (!res.ok) token_[0] = 0;  // expired or refused: log in again next time
    return res;
  }

 private:
  // Exchange the login for a token. NJ Transit limits token requests, so at
  // most one every 10 minutes; the token is reused until it stops working.
  bool login(const CredValues& c, Fetcher& f, const char** error) {
    time_t now = time(nullptr);
    if (lastLogin_ && now - lastLogin_ < 600) {
      *error = "login wait";
      return false;
    }
    lastLogin_ = now ? now : 1;
    static char body[400];
    const char* names[] = {"username", "password"};
    const char* values[] = {c[0], c[1]};
    HttpRequest req;
    snprintf(req.url, sizeof req.url, NJT_HOST NJT_TOKEN_PATH);
    req.method = "POST";
    req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
    req.body = body;
    req.bodyLen = njtMultipart(body, sizeof body, names, values, 2);
    if (!req.bodyLen) {
      *error = "login too long";
      return false;
    }
    bool ok = false;
    int status = f.fetch(req, [&](ByteSource& src, int) {
      static char reply[512];
      if (!readBody(src, reply, sizeof reply)) {
        *error = "bad reply";
        return false;
      }
      ok = parseNjtToken(reply, token_, sizeof token_, error);
      return ok;
    });
    if (status != 200 && !*error) *error = "login HTTP error";
    return ok;
  }

  char token_[160] = "";
  time_t lastLogin_ = 0;
};

// MBTA: optional free API key (lifts the 20 requests/minute keyless limit).
const CredField kMbtaFields[] = {{"mbtaKey", "MBTA API key (optional)", true, false}};

class MbtaRail : public TimetableRail {
 public:
  MbtaRail() : TimetableRail("mbta", "bos") {}
  int credFields(const CredField** out) const override {
    *out = kMbtaFields;
    return 1;
  }
  LiveResult live(const Query& q, const CredValues& c, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    LiveResult res;
    Resolved r = resolve(q);
    HttpRequest req;
    if (!r.ok() || !mbtaPredictionsUrl(r, req.url, sizeof req.url)) {
      res.error = "bad station";
      return res;
    }
    if (c[0][0]) {
      req.headerName = "x-api-key";
      req.headerValue = c[0];
    }
    int status = f.fetch(req, [&](ByteSource& body, int) {
      MbtaResult m = parseMbtaPredictions(body, r, notBefore, out, n, cap);
      res.ok = m.ok;
      res.error = m.error;
      res.seen = m.predictions;
      return m.ok;
    });
    if (status != 200 && !res.error) res.error = status < 0 ? "network error" : "HTTP error";
    return res;
  }
};

}  // namespace

bool readBody(ByteSource& src, char* buf, size_t cap) {
  size_t i = 0;
  int c;
  while ((c = src.read()) >= 0) {
    if (i + 1 >= cap) return false;
    buf[i++] = (char)c;
  }
  buf[i] = 0;
  return true;
}

Provider& metroNorthProvider() {
  static MtaRail p("mnr", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr");
  return p;
}
Provider& lirrProvider() {
  static MtaRail p("lirr", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/lirr%2Fgtfs-lirr");
  return p;
}
Provider& njTransitProvider() {
  static NjTransit p;
  return p;
}
Provider& mbtaRailProvider() {
  static MbtaRail p;
  return p;
}
