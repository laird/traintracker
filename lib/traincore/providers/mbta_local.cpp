// MBTA bus, subway and light rail (Boston), via the V3 API. Too many stops to
// store (~8,000), so the setup page searches by route ("1", "SL1", "Red",
// "Green-B") and the device lists that route's stops in each direction.
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../mbta_v3.h"
#include "json_source.h"
#include "providers.h"
#include "../service_notes.h"

namespace {
const char* kApi = "https://api-v3.mbta.com";
const CredField kFields[] = {{"mbtaKey", "MBTA API key (optional)", true, false}};

bool containsNoCase(const char* hay, const char* needle) {
  size_t n = strlen(needle);
  if (!n) return false;
  for (; *hay; hay++)
    if (!strncasecmp(hay, needle, n)) return true;
  return false;
}

class MbtaLocal : public Provider {
 public:
  const char* key() const override { return "mbtabus"; }
  const char* name() const override { return "MBTA bus & subway"; }
  const char* cityKey() const override { return "bos"; }
  const char* searchHint() const override { return "Route, e.g. 1, SL1, Red, Green-B"; }
  int credFields(const CredField** out) const override {
    *out = kFields;
    return 1;
  }

  int search(const char* text, const CredValues& c, Fetcher& f, StopChoice* out, int cap,
             const char** error) override {
    struct Route {
      char id[24], name[32], dest[2][32];
    } routes[2];
    int numRoutes = 0;

    // 1. Which route(s) does the text name?
    HttpRequest req = request(c);
    snprintf(req.url, sizeof req.url,
             "%s/routes?filter%%5Btype%%5D=0,1,3&fields%%5Broute%%5D=short_name,long_name,direction_destinations",
             kApi);
    int status = f.fetch(req, [&](ByteSource& body, int) {
      JsonDocument filter;
      JsonObject fd = filter["data"].add<JsonObject>();
      fd["id"] = true;
      fd["attributes"]["short_name"] = true;
      fd["attributes"]["long_name"] = true;
      fd["attributes"]["direction_destinations"] = true;
      JsonDocument doc;
      JsonByteReader reader{body};
      if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc["data"].is<JsonArrayConst>())
        return false;  // (a filtered parse accepts anything: check the shape)
      // Exact id / number first, then names containing the text.
      for (int pass = 0; pass < 2 && numRoutes < 2; pass++) {
        for (JsonObjectConst r : doc["data"].as<JsonArrayConst>()) {
          const char* id = r["id"] | "";
          const char* shortName = r["attributes"]["short_name"] | "";
          const char* longName = r["attributes"]["long_name"] | "";
          bool match = pass == 0 ? (!strcasecmp(id, text) || !strcasecmp(shortName, text))
                                 : (containsNoCase(longName, text) && strcasecmp(id, text) && strcasecmp(shortName, text));
          if (!match || numRoutes == 2) continue;
          Route& rt = routes[numRoutes++];
          copyField(rt.id, sizeof rt.id, id);
          copyField(rt.name, sizeof rt.name, *shortName ? shortName : longName);
          for (int d = 0; d < 2; d++) copyField(rt.dest[d], sizeof rt.dest[d], r["attributes"]["direction_destinations"][d] | "");
        }
      }
      return true;
    });
    if (status != 200) {
      *error = status < 0 ? "offline" : "search failed";
      return 0;
    }
    if (!numRoutes) {
      *error = "no such route";
      return 0;
    }

    // 2. Its stops, each direction.
    int n = 0;
    for (int r = 0; r < numRoutes; r++) {
      for (int d = 0; d < 2; d++) {
        HttpRequest sreq = request(c);
        snprintf(sreq.url, sizeof sreq.url,
                 "%s/stops?filter%%5Broute%%5D=%s&filter%%5Bdirection_id%%5D=%d&fields%%5Bstop%%5D=name", kApi,
                 routes[r].id, d);
        f.fetch(sreq, [&](ByteSource& body, int) {
          JsonDocument filter;
          JsonObject fd = filter["data"].add<JsonObject>();
          fd["id"] = true;
          fd["attributes"]["name"] = true;
          JsonDocument doc;
          JsonByteReader reader{body};
          if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc["data"].is<JsonArrayConst>())
            return false;
          for (JsonObjectConst s : doc["data"].as<JsonArrayConst>()) {
            if (n == cap) break;
            StopChoice& ch = out[n++];
            copyField(ch.stop, sizeof ch.stop, s["id"] | "");
            copyField(ch.name, sizeof ch.name, s["attributes"]["name"] | "");
            copyField(ch.route, sizeof ch.route, routes[r].id);
            snprintf(ch.dir, sizeof ch.dir, "%d", d);
            snprintf(ch.label, sizeof ch.label, "%s to %s: %s", routes[r].name, routes[r].dest[d], ch.name);
          }
          return true;
        });
      }
    }
    if (!n) *error = "no stops";
    return n;
  }

  LiveResult live(const Query& q, const CredValues& c, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    LiveResult res;
    if (!q.stop[0]) {
      res.error = "no stop";
      return res;
    }
    HttpRequest req = request(c);
    int dir = q.dir[0] ? (q.dir[0] - '0') & 1 : -1;
    if (!mbtaUrl(q.stop, q.route, "", dir, req.url, sizeof req.url)) {
      res.error = "bad stop";
      return res;
    }
    int status = f.fetch(req, [&](ByteSource& body, int) {
      MbtaResult m = parseMbtaPredictions(body, nullptr, -1, -1, notBefore, out, n, cap);
      for (int i = 0; i < *n; i++)
        if (!out[i].color) out[i].color = routeColor(out[i].routeLabel[0] ? out[i].routeLabel : q.route);
      res.ok = m.ok;
      res.error = m.error;
      res.seen = m.predictions;
      return m.ok;
    });
    if (status != 200 && !res.error) res.error = status < 0 ? "network error" : "HTTP error";
    if (q.route[0] && notes_.due(300)) updateNotes(q, c, f);
    return res;
  }
  int serviceNotes(const ServiceNote** out) const override { return notes_.get(out); }
  void forget() override { notes_ = NoteList(); }

 private:
  // The MBTA's alerts for this route at this stop, every 5 minutes.
  void updateNotes(const Query& q, const CredValues& c, Fetcher& f) {
    notes_.fetchedAt = providerNow();
    char line[28];
    const char* r = q.route;
    if (isdigit((unsigned char)r[0])) snprintf(line, sizeof line, "Route %s", r);
    else if (!strncmp(r, "Green-", 6)) snprintf(line, sizeof line, "Green Line %s", r + 6);
    else if (!strcmp(r, "Red") || !strcmp(r, "Orange") || !strcmp(r, "Blue") || !strcmp(r, "Green") ||
             !strcmp(r, "Mattapan"))
      snprintf(line, sizeof line, "%s Line", r);
    else snprintf(line, sizeof line, "%s", r);
    HttpRequest req = request(c);
    if (!mbtaAlertsUrl(q.route, req.url, sizeof req.url)) return;
    ServiceNote list[NoteList::kCap];
    const char* err = nullptr;
    int got = -1;
    f.fetch(req, [&](ByteSource& body, int) {
      got = parseMbtaAlerts(body, q.route, q.stop, line, list, NoteList::kCap, &err);
      return got >= 0;
    });
    if (got < 0) return;
    memcpy(notes_.list, list, sizeof list);
    notes_.n = got;
    notes_.goodAt = providerNow();
  }
  NoteList notes_;

  // The MBTA's line colors, shown as a dot before the trip: Departure::kHasColor | 0xRRGGBB.
  static uint32_t routeColor(const char* id) {
    if (!id || !*id) return 0;
    uint32_t rgb = 0xFFC72C;  // buses: yellow
    if (!strcmp(id, "Red") || !strcmp(id, "Mattapan")) rgb = 0xDA291C;
    else if (!strcmp(id, "Orange")) rgb = 0xED8B00;
    else if (!strcmp(id, "Blue")) rgb = 0x003DA5;
    else if (!strncmp(id, "Green", 5)) rgb = 0x00843D;
    else if (!strncmp(id, "CR-", 3)) rgb = 0x80276C;
    else if (!strncmp(id, "Boat-", 5)) rgb = 0x008EAA;
    else if (!strncmp(id, "SL", 2)) rgb = 0x7C878E;  // Silver Line
    return Departure::kHasColor | rgb;
  }

  static HttpRequest request(const CredValues& c) {
    HttpRequest req;
    if (c[0][0]) {
      req.headerName = "x-api-key";
      req.headerValue = c[0];
    }
    return req;
  }
};
}  // namespace

Provider& mbtaLocalProvider() {
  static MbtaLocal p;
  return p;
}
