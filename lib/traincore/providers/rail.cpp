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
#include "../njt_api.h"
#include "../cancellations.h"
#include "../service_notes.h"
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

// What a note is about, for the screen: the rider's line ("Harlem line"), or
// the alert's own line through the station, or the railroad.
void noteLine(const GtfsAlert& a, const Resolved& r, ServiceNote* n) {
  const NetData& net = *r.net;
  int line = r.line;
  for (int i = 0; i < a.numRoutes && line < 0; i++) {
    int l = lineIndex(net, a.routes[i]);
    if (l >= 0 && ((net.stations[r.station].lines >> l) & 1)) line = l;
  }
  if (line >= 0) snprintf(n->line, sizeof n->line, "%s line", net.lines[line].name);
  else snprintf(n->line, sizeof n->line, "%s", net.name);
}

// GTFS-realtime alerts -> the notes for r (active now). Optionally also the
// cancellations they describe (NJ Transit).
bool notesFromGtfsAlerts(ByteSource& body, int length, const Resolved& r, NoteList* notes, Cancellation* cancels,
                         int* numCancels, int cancelCap) {
  struct Ctx {
    const Resolved* r;
    int64_t now;
    ServiceNote list[NoteList::kCap];
    int n;
    Cancellation* cancels;
    int* numCancels;
    int cancelCap;
  };
  static Ctx ctx;
  ctx.r = &r;
  ctx.now = providerNow();
  ctx.n = 0;
  ctx.cancels = cancels;
  ctx.numCancels = numCancels;
  ctx.cancelCap = cancelCap;
  if (numCancels) *numCancels = 0;
  const char* err = nullptr;
  bool ok = parseGtfsRtAlerts(body, length > 0 ? (uint32_t)length : 0, [](const GtfsAlert& a, void* p) {
    Ctx& x = *(Ctx*)p;
    if (x.cancels && *x.numCancels < x.cancelCap && parseCancellation(a, *x.r->net, &x.cancels[*x.numCancels])) {
      (*x.numCancels)++;
      return;
    }
    ServiceNote n;
    if (!a.activeAt(x.now) || !alertConcerns(a, *x.r)) return;
    if (!noteFromText(a.header[0] ? a.header : a.description, &n)) return;
    noteLine(a, *x.r, &n);
    addNote(x.list, &x.n, NoteList::kCap, n);
  }, &ctx, &err);
  if (!ok) return false;
  memcpy(notes->list, ctx.list, sizeof ctx.list);
  notes->n = ctx.n;
  notes->goodAt = providerNow();
  return true;
}

class MtaRail : public TimetableRail {
 public:
  MtaRail(const char* key, const char* name, const char* url, const char* alertsUrl)
      : TimetableRail(key, "nyc", name), url_(url), alertsUrl_(alertsUrl) {}
  LiveResult live(const Query& q, const CredValues&, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s", url_);
    LiveResult res = fetchGtfsRt(f, req, q, notBefore, out, n, cap);
    // The MTA's service alerts for this railroad, every 3 minutes: delays,
    // buses replacing trains, skipped stations ...
    if (notes_.due(180)) {
      notes_.fetchedAt = providerNow();
      Resolved r = resolve(q);
      HttpRequest a;
      snprintf(a.url, sizeof a.url, "%s", alertsUrl_);
      if (r.ok())
        f.fetch(a, [&](ByteSource& body, int length) {
          return notesFromGtfsAlerts(body, length, r, &notes_, nullptr, nullptr, 0);
        });
    }
    return res;
  }
  int serviceNotes(const ServiceNote** out) const override { return notes_.get(out); }
  void forget() override { notes_ = NoteList(); }

 private:
  const char* url_;
  const char* alertsUrl_;
  NoteList notes_;
};

// NJ Transit: each user's own RailData login (their terms forbid sharing one).
const CredField kNjtFields[] = {
    {"njtUser", "NJ Transit API user ID (not your email)", false, true},
    {"njtPass", "NJ Transit API password", true, true},
};

class NjTransit : public TimetableRail {
 public:
  NjTransit() : TimetableRail("njt", "nyc", "NJ Transit"), gtfs_(kNjtRailGtfs) {}
  int credFields(const CredField** out) const override {
    *out = kNjtFields;
    return 2;
  }
  bool hasLive(const CredValues& c) const override { return c[0][0] && c[1][0]; }

  // Live trains from NJ Transit's GTFS-realtime feed (njt_api.h does the login).
  LiveResult live(const Query& q, const CredValues& c, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    LiveResult res;
    if (!hasLive(c)) {
      res.error = "no login";
      return res;
    }
    Resolved r = resolve(q);
    if (!r.ok()) {
      res.error = "bad station";
      return res;
    }
    const char* err = nullptr;
    res.httpStatus = gtfs_.call("getTripUpdates", nullptr, 0, c, f, [&](ByteSource& body, int length) {
      GtfsRtResult g = parseGtfsRt(body, length > 0 ? (uint32_t)length : 0, r, notBefore, out, n, cap);
      res.ok = g.ok;
      res.error = g.error;
      res.feedTime = g.feedTimestamp;
      res.seen = g.tripsSeen;
      return g.ok;
    }, &err);
    if (!res.ok && err) res.error = err;
    else if (!res.ok && !res.error) res.error = "HTTP error";
    if (res.ok) updateCancellations(q, c, f);
    return res;
  }

  int cancellations(const Cancellation** out) const override {
    *out = cancelled_;
    return numCancelled_;
  }

  int serviceNotes(const ServiceNote** out) const override { return notes_.get(out); }

  void forget() override {
    gtfs_.forget();
    numCancelled_ = 0;
    alertsAt_ = 0;
    notes_ = NoteList();
  }
  bool canCheckLogin() const override { return true; }

  // Getting an account: free, but NJ Transit approves each one by hand.
  const char* signupUrl() const override { return "https://developer.njtransit.com/registration/register"; }
  const char* signupSteps() const override {
    return "Register (free) on NJ Transit's developer site, on a phone or computer with internet.\n"
           "Enter your name, email, phone and address, then the code NJ Transit emails you.\n"
           "Choose a user ID and password. The user ID (like LAIRD) is what goes here, not your email.\n"
           "Select GTFS-RAIL (the live train times the tracker uses), accept the terms and submit.\n"
           "Wait for NJ Transit's approval email (ours took 4\u00bd days). Then enter the user ID and "
           "password here and press Check login. Until then the tracker shows the timetable.";
  }

  int loginStatus(const CredValues& c, char* msg, size_t cap) override {
    if (!hasLive(c)) {
      if (cap) msg[0] = 0;
      return 0;
    }
    if (gtfs_.storedToken(c)) {
      snprintf(msg, cap, "Logged in: the tracker holds a token from NJ Transit, so live times are on.");
      return 1;
    }
    const char* err = gtfs_.lastError();
    if (err && (gtfs_.nextLogin() == -1 || !strcmp(err, "daily limit"))) {
      snprintf(msg, cap, "%s", njtLoginMessage(err));
      return -1;
    }
    snprintf(msg, cap, "Not logged in yet: the tracker logs in when it next fetches live times.");
    return 0;
  }

  const char* loginHelp() const override {
    return "NJ Transit allows 10 logins a day per account; each Check login that has to log in uses one.\n"
           "Sign in at NJ Transit to test your password and see whether your account is approved yet"
           "|https://developer.njtransit.com/registration/login\n"
           "Forgot the password? Reset it at NJ Transit|https://developer.njtransit.com/registration/reset";
  }

  // "Check login" on the setup page: logs in now if there's no token (even
  // if a refused login is waiting for its once-a-day retry), keeps the token
  // for live data, and proves it with getAlerts, which isn't rate limited.
  bool checkLogin(const CredValues& c, Fetcher& f, char* msg, size_t cap) override {
    const char* err = nullptr;
    bool held = hasLive(c) && gtfs_.storedToken(c);
    if (!gtfs_.ensureToken(c, f, &err, true)) {
      snprintf(msg, cap, "%s", njtLoginMessage(err));
      return false;
    }
    int status = gtfs_.call("getAlerts", nullptr, 0, c, f, [](ByteSource& src, int) {
      while (src.read() >= 0) {
      }
      return true;
    }, &err);
    if (status == 200) {
      snprintf(msg, cap, "%s Live NJ Transit data is on. (Tokens last 24 hours; the tracker renews them by itself.)",
               held ? "Logged in: the tracker's token from NJ Transit works."
                    : "NJ Transit accepted the login and issued a token, and the token works.");
      return true;
    }
    if (err && !strcmp(err, "token expired")) snprintf(msg, cap, "The saved token had expired. Check again to log in afresh.");
    else snprintf(msg, cap, "Couldn't reach NJ Transit (%s). Try again in a minute.", status < 0 ? "no connection" : "server error");
    return false;
  }

 private:
  // NJ Transit's alerts, every 2 minutes (they aren't rate limited): the
  // cancelled trains they describe, placed on the timetable, and line-wide
  // news (delays, buses ...) for the rider's line.
  void updateCancellations(const Query& q, const CredValues& c, Fetcher& f) {
    time_t now = providerNow();
    if (alertsAt_ && now - alertsAt_ < 120) return;
    alertsAt_ = now;
    notes_.fetchedAt = now;
    Resolved r = resolve(q);
    if (!r.ok()) return;
    static Cancellation list[kMaxCancelled];
    int n = 0;
    bool ok = false;
    const char* err = nullptr;
    gtfs_.call("getAlerts", nullptr, 0, c, f, [&](ByteSource& body, int length) {
      ok = notesFromGtfsAlerts(body, length, r, &notes_, list, &n, kMaxCancelled);
      return ok;
    }, &err);
    if (!ok) return;  // keep the last good list
    memcpy(cancelled_, list, sizeof cancelled_);
    numCancelled_ = n;
  }

  static const int kMaxCancelled = 12;
  NjtSession gtfs_;
  NoteList notes_;
  Cancellation cancelled_[kMaxCancelled];
  int numCancelled_ = 0;
  time_t alertsAt_ = 0;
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
    if (notes_.due(300)) updateNotes(r, q, c, f);
    return res;
  }
  int serviceNotes(const ServiceNote** out) const override { return notes_.get(out); }
  void forget() override { notes_ = NoteList(); }

 private:
  // The MBTA's alerts for the rider's line (or every line through the
  // station), every 5 minutes.
  void updateNotes(const Resolved& r, const Query& q, const CredValues& c, Fetcher& f) {
    notes_.fetchedAt = providerNow();
    char routes[160] = "";
    for (int l = 0; l < r.net->numLines; l++) {
      if (r.line >= 0 ? l != r.line : !((r.net->stations[r.station].lines >> l) & 1)) continue;
      size_t len = strlen(routes);
      snprintf(routes + len, sizeof routes - len, "%s%s", len ? "," : "", r.net->lines[l].id);
    }
    for (char* p = routes; *p; p++)
      if (*p == '|') *p = ',';
    char line[28];
    if (r.line >= 0) snprintf(line, sizeof line, "%s line", r.net->lines[r.line].name);
    else snprintf(line, sizeof line, "%s", r.net->name);
    HttpRequest req;
    if (!mbtaAlertsUrl(routes, req.url, sizeof req.url)) return;
    if (c[0][0]) {
      req.headerName = "x-api-key";
      req.headerValue = c[0];
    }
    ServiceNote list[NoteList::kCap];
    const char* err = nullptr;
    int got = -1;
    f.fetch(req, [&](ByteSource& body, int) {
      got = parseMbtaAlerts(body, routes, q.stop, line, list, NoteList::kCap, &err);
      return got >= 0;
    });
    if (got < 0) return;
    memcpy(notes_.list, list, sizeof list);
    notes_.n = got;
    notes_.goodAt = providerNow();
  }
  NoteList notes_;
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
  static MtaRail p("mnr", "Metro-North", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr",
                   "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/camsys%2Fmnr-alerts");
  return p;
}
Provider& lirrProvider() {
  static MtaRail p("lirr", "Long Island Rail Road", "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/lirr%2Fgtfs-lirr",
                   "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/camsys%2Flirr-alerts");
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
