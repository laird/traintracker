// Commuter railroads with built-in timetables: Metro-North, LIRR (MTA
// GTFS-realtime), NJ Transit (RailData GTFS-realtime, user login) and MBTA
// Commuter Rail (V3 API).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "../mbta_v3.h"
#include "../njt.h"
#include "providers.h"

namespace {

bool containsNoCase(const char* hay, const char* needle) {
  size_t n = strlen(needle);
  if (!n) return false;
  for (; *hay; hay++)
    if (!strncasecmp(hay, needle, n)) return true;
  return false;
}

// "Grand Central, Stamford" from station indices.
void joinNames(const NetData& net, const int* idx, int n, char* out, size_t cap) {
  out[0] = 0;
  for (int i = 0; i < n; i++) {
    if (i) strncat(out, ", ", cap - strlen(out) - 1);
    strncat(out, net.stations[idx[i]].name, cap - strlen(out) - 1);
  }
}

// Base for railroads whose stations and schedule are in a timetable table
// (compiled in from data/<key>.h, or downloaded; see network.h).
class TimetableRail : public Provider {
 public:
  TimetableRail(const char* key, const char* city, const char* name) : key_(key), city_(city), name_(name) {}
  const char* key() const override { return key_; }
  const char* name() const override { return name_; }
  const char* cityKey() const override { return city_; }
  bool needsTimetable() const override { return true; }
  const NetData* timetable() const override { return agencyByKey(key_); }
  const char* searchHint() const override { return "Station name"; }

  // Stations whose name contains the text. Works offline: the table is local.
  int search(const char* text, const CredValues&, Fetcher&, StopChoice* out, int cap, const char** error) override {
    const NetData* net = timetable();
    if (!net) {
      *error = "timetable not downloaded yet";
      return 0;
    }
    int n = 0;
    for (int i = 0; i < net->numStations && n < cap; i++) {
      const NetStation& st = net->stations[i];
      if (!containsNoCase(st.name, text) && !containsNoCase(st.shortName, text)) continue;
      StopChoice& c = out[n++];
      snprintf(c.stop, sizeof c.stop, "%s", st.id);
      snprintf(c.name, sizeof c.name, "%s", st.name);
      snprintf(c.label, sizeof c.label, "%s", st.name);
      c.needsOptions = true;
    }
    if (!n) *error = "no such station";
    return n;
  }

  // Directions from the station, labelled by where trains go -- for all lines,
  // and per line where several lines stop.
  int options(const StopChoice& group, const CredValues&, Fetcher&, StopChoice* out, int cap,
              const char** error) override {
    const NetData* net = timetable();
    int st = net ? stationIndex(*net, group.stop) : -1;
    if (st < 0) {
      *error = "unknown station";
      return 0;
    }
    int lines = 0;
    for (int l = 0; l < net->numLines; l++) lines += stationOnLine(*net, st, l);
    int n = 0;
    for (int l = -1; l < net->numLines && n < cap; l++) {
      if (l >= 0 && (lines < 2 || !stationOnLine(*net, st, l))) continue;
      for (int dir = 1; dir >= 0 && n < cap; dir--) {
        Resolved r;
        r.net = net;
        r.station = st;
        r.line = l;
        r.inbound = dir;
        int dest[3];
        int nd = commonDestinations(r, dir, dest, 3);
        if (!nd) continue;
        StopChoice& c = out[n++];
        snprintf(c.stop, sizeof c.stop, "%s", net->stations[st].id);
        snprintf(c.name, sizeof c.name, "%s", net->stations[st].name);
        snprintf(c.route, sizeof c.route, "%s", l >= 0 ? net->lines[l].id : "");
        snprintf(c.dir, sizeof c.dir, "%s", dir ? "in" : "out");
        char to[56];
        joinNames(*net, dest, nd, to, sizeof to);
        if (l >= 0) snprintf(c.label, sizeof c.label, "%s line: to %s", net->lines[l].name, to);
        else snprintf(c.label, sizeof c.label, "To %s", to);
      }
    }
    if (!n) *error = "no trains here";
    return n;
  }

 private:
  const char* key_;
  const char* city_;
  const char* name_;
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
  res.httpStatus = status;
  return res;
}

class MtaRail : public TimetableRail {
 public:
  MtaRail(const char* key, const char* name, const char* url) : TimetableRail(key, "nyc", name), url_(url) {}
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
    {"njtUser", "NJ Transit API user ID (not your email)", false, true},
    {"njtPass", "NJ Transit API password", true, true},
};

class NjTransit : public TimetableRail {
 public:
  NjTransit() : TimetableRail("njt", "nyc", "NJ Transit") {}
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
    if (!token_[0]) restore();
    checkAccount(c);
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
    // NJ Transit answers an expired or unknown token with HTTP 500 and
    // {"errorMessage":"Invalid token."}: log in again (when allowed). Anything
    // else (no connection, a busy server) keeps the token: logins are scarce.
    if (res.httpStatus == 500 || res.httpStatus == 401 || res.httpStatus == 403) {
      setToken("");
      res.error = "token expired";
    }
    return res;
  }

  void forget() override {
    token_[0] = 0;
    restored_ = false;
    account_ = 0;
    numLogins_ = 0;
    fails_ = 0;
  }

  bool canCheckLogin() const override { return true; }

  // "Check login" on the setup page. Uses the token the tracker already holds
  // for this login, or gets one (counts toward the daily logins, but the
  // token is kept and used for live data, so nothing is wasted). Either way
  // it then proves the token with one small data request (getAlerts, which
  // NJ Transit doesn't rate limit).
  bool checkLogin(const CredValues& c, Fetcher& f, char* msg, size_t cap) override {
    if (!hasLive(c)) {
      snprintf(msg, cap, "Enter your NJ Transit user ID and password.");
      return false;
    }
    if (!token_[0]) restore();
    checkAccount(c);
    bool fresh = false;
    if (!token_[0]) {
      const char* err = nullptr;
      if (!login(c, f, &err)) {
        snprintf(msg, cap, "%s", loginMessage(err));
        return false;
      }
      fresh = true;
    }
    int status = tryToken(f);
    if (status == 200) {
      snprintf(msg, cap, "%s Live NJ Transit data is on. (Tokens last 24 hours; the tracker renews them by itself.)",
               fresh ? "NJ Transit accepted the login and issued a token, and the token works."
                     : "Logged in: the tracker's token from NJ Transit works.");
      return true;
    }
    if (status == 500 || status == 401 || status == 403) {
      setToken("");  // expired: the next check or live fetch logs in again
      snprintf(msg, cap, "The saved token has expired. Check again to log in afresh.");
    } else {
      snprintf(msg, cap, "Couldn't reach NJ Transit (%s). Try again in a minute.",
               status < 0 ? "no connection" : "server error");
    }
    return false;
  }

  // NJ Transit allows 10 token requests a day per account (shared with its
  // isValidToken call). The tracker uses at most this many in any 24 hours,
  // leaving the rest for the account holder.
  static const int kMaxLoginsPerDay = 6;

 private:
  // Exchange the login for a token, within the limits: at most
  // kMaxLoginsPerDay in any 24 hours, at least 10 minutes apart, and after
  // failed logins 20, 40, 80 ... minutes apart (up to 6 hours). The token and
  // the login history are kept across restarts (ProviderStore), so restarts,
  // updates and power cuts don't use up logins.
  bool login(const CredValues& c, Fetcher& f, const char** error) {
    time_t now = providerNow();
    int recent = 0;
    for (int i = 0; i < numLogins_; i++) recent += now - logins_[i] < 86400;
    if (recent >= kMaxLoginsPerDay) {
      *error = "login limit";
      return false;
    }
    time_t wait = 600;
    for (int i = 0; i < fails_ && wait < 6 * 3600; i++) wait *= 2;
    if (wait > 6 * 3600) wait = 6 * 3600;
    if (numLogins_ && now - logins_[numLogins_ - 1] < wait) {
      *error = "login wait";
      return false;
    }
    recordLogin(now ? now : 1);
    static char body[400];
    const char* names[] = {"username", "password"};
    const char* values[] = {c[0], c[1]};
    HttpRequest req;
    snprintf(req.url, sizeof req.url, NJT_HOST NJT_TOKEN_PATH);
    req.method = "POST";
    req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
    req.body = body;
    req.bodyLen = njtMultipart(body, sizeof body, names, values, 2);
    req.errorBody = true;  // NJ Transit explains a refusal in the body, whatever the status
    if (!req.bodyLen) {
      *error = "login too long";
      return false;
    }
    bool ok = false;
    char token[sizeof token_] = "";
    int status = f.fetch(req, [&](ByteSource& src, int) {
      static char reply[512];
      if (!readBody(src, reply, sizeof reply)) {
        *error = "bad reply";
        return false;
      }
      ok = parseNjtToken(reply, token, sizeof token, error);
      return ok;
    });
    if (status < 0 && !*error) *error = "offline";
    else if (status != 200 && !*error) *error = "login HTTP error";
    fails_ = ok ? 0 : fails_ + 1;
    // NJ Transit's own daily count is used up (10 a day, reset at midnight):
    // wait the longest (6 hours) rather than keep asking.
    if (*error && !strcmp(*error, "daily limit")) fails_ = 6;
    saveHistory();
    if (ok) setToken(token);
    return ok;
  }

  // A different user ID or password (fixed on the setup page): start afresh,
  // without waiting out the old login's failures. Kept as a hash, not the login.
  void checkAccount(const CredValues& c) {
    uint32_t h = 2166136261u;
    for (int k = 0; k < 2; k++)
      for (const char* p = c[k]; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    if (h == account_) return;
    bool known = account_ != 0;
    account_ = h;
    char stored[12] = "", now[12];
    snprintf(now, sizeof now, "%08lx", (unsigned long)h);
    ProviderStore* s = providerStore();
    if (s) s->get("njtAccount", stored, sizeof stored);
    if (!strcmp(stored, now) || (!known && !s)) return;
    if (s && !stored[0] && !known) {  // first run with a store: just remember it
      s->put("njtAccount", now);
      return;
    }
    setToken("");
    fails_ = 0;
    if (s) s->put("njtAccount", now);
    saveHistory();
  }

  // A data request with the token: 200 if it works.
  int tryToken(Fetcher& f) {
    static char body[300];
    const char* names[] = {"token"};
    const char* values[] = {token_};
    HttpRequest req;
    snprintf(req.url, sizeof req.url, NJT_HOST NJT_ALERTS_PATH);
    req.method = "POST";
    req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
    req.body = body;
    req.bodyLen = njtMultipart(body, sizeof body, names, values, 1);
    return f.fetch(req, [](ByteSource& src, int) {
      while (src.read() >= 0) {
      }
      return true;
    });
  }

  static const char* loginMessage(const char* err) {
    if (!err) return "NJ Transit didn't accept the login.";
    if (!strcmp(err, "login refused")) return "NJ Transit refused the user ID or password.";
    if (!strcmp(err, "unknown user ID"))
      return "NJ Transit doesn't know that user ID. Use your developer user ID (like LAIRD), not your email address.";
    if (!strcmp(err, "daily limit"))
      return "NJ Transit's 10 logins for today are used up (they reset at midnight). The tracker will log in tomorrow.";
    if (!strcmp(err, "login limit"))
      return "The tracker has used its 6 logins for the last 24 hours, leaving NJ Transit's other 4 for you. Try later.";
    if (!strcmp(err, "login wait")) return "A login just failed. The tracker waits a little before trying again.";
    if (!strcmp(err, "offline")) return "Couldn't reach NJ Transit: is the tracker online?";
    if (!strcmp(err, "login missing")) return "Enter your NJ Transit user ID and password.";
    return "NJ Transit didn't accept the login (an unexpected reply).";
  }

  void setToken(const char* t) {
    snprintf(token_, sizeof token_, "%s", t);
    if (ProviderStore* s = providerStore()) s->put("njtToken", t);
  }

  // After a restart: the token and login history from flash.
  void restore() {
    if (restored_) return;
    restored_ = true;
    ProviderStore* s = providerStore();
    if (!s) return;
    s->get("njtToken", token_, sizeof token_);
    char h[120] = "";
    if (!s->get("njtLogins", h, sizeof h)) return;
    // "fails t1 t2 ...": consecutive failures, then recent login times.
    const char* p = h;
    char* end;
    fails_ = (int)strtol(p, &end, 10);
    p = end;
    numLogins_ = 0;
    while (numLogins_ < kMaxLoginsPerDay) {
      long long t = strtoll(p, &end, 10);
      if (end == p) break;
      logins_[numLogins_++] = (time_t)t;
      p = end;
    }
  }

  void recordLogin(time_t t) {
    if (numLogins_ == kMaxLoginsPerDay) {
      memmove(logins_, logins_ + 1, sizeof logins_[0] * (kMaxLoginsPerDay - 1));
      numLogins_--;
    }
    logins_[numLogins_++] = t;
  }

  void saveHistory() {
    ProviderStore* s = providerStore();
    if (!s) return;
    char h[120];
    int n = snprintf(h, sizeof h, "%d", fails_);
    for (int i = 0; i < numLogins_ && n < (int)sizeof h; i++)
      n += snprintf(h + n, sizeof h - n, " %lld", (long long)logins_[i]);
    s->put("njtLogins", h);
  }

  char token_[160] = "";
  bool restored_ = false;
  time_t logins_[kMaxLoginsPerDay] = {};
  int numLogins_ = 0;
  int fails_ = 0;  // failed logins in a row
  uint32_t account_ = 0;  // hash of the login in use
};

// MBTA: optional free API key (lifts the 20 requests/minute keyless limit).
const CredField kMbtaFields[] = {{"mbtaKey", "MBTA API key (optional)", true, false}};

class MbtaRail : public TimetableRail {
 public:
  MbtaRail() : TimetableRail("mbta", "bos", "MBTA Commuter Rail") {}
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
  static MtaRail p("mnr", "Metro-North", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr");
  return p;
}
Provider& lirrProvider() {
  static MtaRail p("lirr", "Long Island Rail Road", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/lirr%2Fgtfs-lirr");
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
