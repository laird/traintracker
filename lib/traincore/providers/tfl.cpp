// London: Tube, Elizabeth line, Overground, DLR, trams, buses and National
// Rail at TfL stops, via the TfL Unified API (https://api.tfl.gov.uk). Works
// without a key; an optional free app key raises TfL's rate limit.
//
// Setup: search by name -> pick a station or bus stop pair -> pick a platform
// (line + direction, e.g. "Victoria · Northbound - Platform 6") or a side of
// the road ("Stop OP, towards Marble Arch").
#include <stdio.h>
#include <string.h>

#include "../mbta_v3.h"  // parseIso8601
#include "json_source.h"
#include "providers.h"
#include "../service_notes.h"

namespace {
const char* kApi = "https://api.tfl.gov.uk";
const char* kModes = "tube,elizabeth-line,overground,dlr,tram,bus";  // National Rail: not in TfL arrivals
const CredField kFields[] = {{"tflKey", "TfL app key (optional)", true, false}};

// "Oxford Circus Underground Station" -> "Oxford Circus".
void shortName(const char* in, char* out, size_t cap) {
  copyField(out, cap, in);
  static const char* const kSuffixes[] = {" Underground Station", " DLR Station", " Rail Station", " (London)",
                                          " Bus Station", " Station", " (H&C Line)", " (Dist&Picc Line)"};
  for (const char* suf : kSuffixes) {
    size_t n = strlen(out), m = strlen(suf);
    if (n > m && !strcmp(out + n - m, suf)) out[n - m] = 0;
  }
}

class Tfl : public Provider {
 public:
  const char* key() const override { return "tfl"; }
  const char* name() const override { return "TfL (Tube, rail, bus)"; }
  const char* cityKey() const override { return "lon"; }
  const char* trackWord() const override { return "Plat"; }
  const char* searchHint() const override { return "Station or stop name, e.g. Oxford Circus"; }
  int credFields(const CredField** out) const override {
    *out = kFields;
    return 1;
  }

  int search(const char* text, const CredValues& c, Fetcher& f, StopChoice* out, int cap,
             const char** error) override {
    char q[96];
    urlEncode(text, q, sizeof q);
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s/StopPoint/Search/%s?modes=%s&maxResults=12%s", kApi, q, kModes,
             keyParam(c, '&'));
    int n = 0;
    int status = f.fetch(req, [&](ByteSource& body, int) {
      JsonDocument filter;
      JsonObject m = filter["matches"].add<JsonObject>();
      m["id"] = true;
      m["name"] = true;
      m["modes"] = true;
      JsonDocument doc;
      JsonByteReader reader{body};
      if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc["matches"].is<JsonArrayConst>()) {
        *error = "bad reply";
        return false;
      }
      for (JsonObjectConst match : doc["matches"].as<JsonArrayConst>()) {
        if (n == cap) break;
        StopChoice& ch = out[n++];
        copyField(ch.stop, sizeof ch.stop, match["id"] | "");
        shortName(match["name"] | "", ch.name, sizeof ch.name);
        char modes[40] = "";
        for (const char* mode : match["modes"].as<JsonArrayConst>()) {
          if (strlen(modes) + strlen(mode) + 3 >= sizeof modes) break;
          if (modes[0]) strcat(modes, ", ");
          strcat(modes, mode);
        }
        snprintf(ch.label, sizeof ch.label, "%s (%s)", ch.name, modes);
        ch.needsOptions = true;
      }
      return true;
    });
    if (status != 200) *error = status < 0 ? "offline" : "search failed";
    else if (!n) *error = "nothing found";
    return n;
  }

  int options(const StopChoice& group, const CredValues& c, Fetcher& f, StopChoice* out, int cap,
              const char** error) override {
    // Bus stops ("490..."; "490G..." groups both sides of the road) and hubs:
    // the individual stops inside (or the stop itself, with its direction).
    if (!strncmp(group.stop, "490", 3) || !strncmp(group.stop, "HUB", 3)) return children(group, c, f, out, cap, error);
    // Stations: the line + platform combinations trains are using now.
    return platforms(group, c, f, out, cap, error);
  }

  LiveResult live(const Query& q, const CredValues& c, Fetcher& f, int64_t notBefore, Departure* out, int* n,
                  int cap) override {
    LiveResult res;
    if (!q.stop[0]) {
      res.error = "no stop";
      return res;
    }
    HttpRequest req;
    if (q.route[0]) {  // smaller reply: one line only
      char line[48];
      urlEncode(q.route, line, sizeof line);
      snprintf(req.url, sizeof req.url, "%s/Line/%s/Arrivals/%s%s", kApi, line, q.stop, keyParam(c, '?'));
    } else {
      snprintf(req.url, sizeof req.url, "%s/StopPoint/%s/Arrivals%s", kApi, q.stop, keyParam(c, '?'));
    }
    sNumLines_ = 0;
    int status = f.fetch(req, [&](ByteSource& body, int) {
      res.ok = parseArrivals(body, q, notBefore, out, n, cap, &res.seen, &res.error);
      return res.ok;
    });
    if (status != 200 && !res.error) res.error = status < 0 ? "network error" : "HTTP error";
    if (res.ok && notes_.due(300)) updateNotes(q, c, f);
    return res;
  }
  int serviceNotes(const ServiceNote** out) const override { return notes_.get(out); }
  void forget() override { notes_ = NoteList(); }

  // Exposed for tests: TfL arrivals JSON -> departures.
  static bool parseArrivals(ByteSource& body, const Query& q, int64_t notBefore, Departure* out, int* n, int cap,
                            int* seen, const char** error) {
    JsonDocument filter;
    JsonObject a = filter.add<JsonObject>();
    for (const char* k : {"lineId", "lineName", "platformName", "destinationName", "towards", "expectedArrival",
                          "modeName", "vehicleId"})
      a[k] = true;
    JsonDocument doc;
    JsonByteReader reader{body};
    // (A filtered parse accepts anything, e.g. an HTML error page: check the shape.)
    if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc.is<JsonArrayConst>()) {
      *error = "bad reply";
      return false;
    }
    for (JsonObjectConst arr : doc.as<JsonArrayConst>()) {
      (*seen)++;
      const char* platform = arr["platformName"] | "";
      if (q.route[0] && strcmp(arr["lineId"] | "", q.route)) continue;
      if (q.dir[0] && strcmp(platform, q.dir)) continue;
      Departure d;
      d.dep = parseIso8601(arr["expectedArrival"] | (const char*)nullptr);
      if (!d.dep || d.dep < notBefore) continue;
      d.live = true;
      copyField(d.trip, sizeof d.trip, arr["vehicleId"] | "");
      const char* dest = arr["destinationName"] | "";
      if (!*dest) dest = arr["towards"] | "";
      shortName(dest, d.dest, sizeof d.dest);
      if (!strcmp(arr["modeName"] | "", "bus")) copyField(d.routeLabel, sizeof d.routeLabel, arr["lineName"] | "");
      d.color = lineColor(arr["lineId"] | "", arr["modeName"] | "");
      // "Northbound - Platform 6" -> track "6" (bus stops use letters instead: not shown)
      const char* p = strstr(platform, "Platform ");
      if (p) copyField(d.track, sizeof d.track, p + 9);
      bool dup = false;  // the same vehicle listed twice
      for (int i = 0; i < *n && !dup; i++) dup = out[i].dep == d.dep && !strcmp(out[i].trip, d.trip);
      if (!dup) insertSorted(out, n, cap, d);
      noteLineSeen(arr["lineId"] | "");
    }
    return true;
  }

  // TfL's status of each line: "Good Service", or "Minor Delays", "Part
  // Suspended" ... with a reason. Exposed for tests. Returns how many notes,
  // or -1 for a bad reply.
  static int parseLineStatus(ByteSource& body, ServiceNote* out, int cap) {
    JsonDocument filter;
    JsonObject l = filter.add<JsonObject>();
    l["id"] = true;
    l["name"] = true;
    l["modeName"] = true;
    JsonObject st = l["lineStatuses"].add<JsonObject>();
    st["statusSeverity"] = true;
    st["statusSeverityDescription"] = true;
    st["reason"] = true;
    JsonDocument doc;
    JsonByteReader reader{body};
    if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc.is<JsonArrayConst>()) return -1;
    int n = 0;
    for (JsonObjectConst line : doc.as<JsonArrayConst>()) {
      for (JsonObjectConst s : line["lineStatuses"].as<JsonArrayConst>()) {
        int sev = s["statusSeverity"] | 10;
        // 10 Good Service, 18 No Issues, 19 Information, 13 No Step Free Access: nothing to say.
        if (sev == 10 || sev == 18 || sev == 19 || sev == 13) continue;
        ServiceNote note;
        snprintf(note.title, sizeof note.title, "%s", s["statusSeverityDescription"] | "Disruption");
        const char* name = line["name"] | "";
        if (!strcmp(line["modeName"] | "", "bus")) snprintf(note.line, sizeof note.line, "Bus %s", name);
        else snprintf(note.line, sizeof note.line, "%s", name);
        // "Victoria Line: Minor delays due to ..." -> "Minor delays due to ..."
        const char* reason = s["reason"] | "";
        const char* colon = strstr(reason, ": ");
        if (colon && colon - reason < 40) reason = colon + 2;
        shortenText(note.text, sizeof note.text, reason);
        note.priority = sev == 1 || sev == 2 || sev == 16 ? 5 : sev == 3 || sev == 4 || sev == 5 || sev == 6 || sev == 8 ||
                                                                  sev == 11 || sev == 20
                                                              ? 4
                                                              : 3;
        addNote(out, &n, cap, note);
      }
    }
    return n;
  }

 private:
  // Lines seen in the last arrivals (for asking their status).
  static char sLines_[4][24];
  static int sNumLines_;
  static void noteLineSeen(const char* id) {
    if (!*id) return;
    for (int i = 0; i < sNumLines_; i++)
      if (!strcmp(sLines_[i], id)) return;
    if (sNumLines_ < 4) snprintf(sLines_[sNumLines_++], sizeof sLines_[0], "%s", id);
  }

  // Each line's status, every 5 minutes.
  void updateNotes(const Query& q, const CredValues& c, Fetcher& f) {
    notes_.fetchedAt = providerNow();
    char ids[110] = "";
    if (q.route[0]) snprintf(ids, sizeof ids, "%s", q.route);
    for (int i = 0; i < sNumLines_ && !q.route[0]; i++) {
      size_t len = strlen(ids);
      snprintf(ids + len, sizeof ids - len, "%s%s", len ? "," : "", sLines_[i]);
    }
    if (!ids[0]) return;
    char enc[160];
    urlEncode(ids, enc, sizeof enc);
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s/Line/%s/Status%s", kApi, enc, keyParam(c, '?'));
    ServiceNote list[NoteList::kCap];
    int got = -1;
    f.fetch(req, [&](ByteSource& body, int) {
      got = parseLineStatus(body, list, NoteList::kCap);
      return got >= 0;
    });
    if (got < 0) return;
    memcpy(notes_.list, list, sizeof list);
    notes_.n = got;
    notes_.goodAt = providerNow();
  }
  NoteList notes_;

  // TfL's published line colors, shown as a dot before the trip (never the
  // roundel): Departure::kHasColor | 0xRRGGBB, 0 if unknown.
  static uint32_t lineColor(const char* lineId, const char* mode) {
    static const struct {
      const char* id;
      uint32_t rgb;
    } kLines[] = {
        {"bakerloo", 0xB36305},     {"central", 0xE32017},          {"circle", 0xFFD300},
        {"district", 0x00782A},     {"hammersmith-city", 0xF3A9BB}, {"jubilee", 0xA0A5A9},
        {"metropolitan", 0x9B0056}, {"northern", 0x000000},         {"piccadilly", 0x003688},
        {"victoria", 0x0098D4},     {"waterloo-city", 0x95CDBA},    {"elizabeth", 0x6950A1},
        {"dlr", 0x00A4A7},          {"tram", 0x84B817},             {"london-overground", 0xEE7C0E},
        // Overground lines, named in 2024.
        {"liberty", 0x61686B},      {"lioness", 0xFFA600},          {"mildmay", 0x006FE6},
        {"suffragette", 0x18A95D},  {"weaver", 0x9B0058},           {"windrush", 0xDC241F},
    };
    for (const auto& l : kLines)
      if (!strcmp(l.id, lineId)) return Departure::kHasColor | l.rgb;
    if (!strcmp(mode, "bus")) return Departure::kHasColor | 0xDC241F;  // London bus red
    if (!strcmp(mode, "overground")) return Departure::kHasColor | 0xEE7C0E;
    return 0;
  }

  static const char* keyParam(const CredValues& c, char sep) {
    static char buf[120];
    if (!c[0][0]) return "";
    char k[96];
    urlEncode(c[0], k, sizeof k);
    snprintf(buf, sizeof buf, "%capp_key=%s", sep, k);
    return buf;
  }

  int children(const StopChoice& group, const CredValues& c, Fetcher& f, StopChoice* out, int cap,
               const char** error) {
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s/StopPoint/%s%s", kApi, group.stop, keyParam(c, '?'));
    int n = 0;
    int status = f.fetch(req, [&](ByteSource& body, int) {
      JsonDocument filter;
      JsonObject root = filter.to<JsonObject>();
      for (JsonObject ch : {root, root["children"].add<JsonObject>()}) {
        ch["naptanId"] = true;
        ch["stopLetter"] = true;
        ch["commonName"] = true;
        ch["additionalProperties"][0]["key"] = true;
        ch["additionalProperties"][0]["value"] = true;
      }
      JsonDocument doc;
      JsonByteReader reader{body};
      if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc["naptanId"].is<const char*>()) {
        *error = "bad reply";
        return false;
      }
      JsonArrayConst kids = doc["children"].as<JsonArrayConst>();
      JsonDocument self;  // a single bus stop: no children, it is the choice
      if (kids.size() == 0) self.add(doc.as<JsonObjectConst>());
      for (JsonObjectConst child : kids.size() ? kids : self.as<JsonArrayConst>()) {
        if (n == cap) break;
        const char* id = child["naptanId"] | "";
        StopChoice& o = out[n];
        copyField(o.stop, sizeof o.stop, id);
        shortName(child["commonName"] | group.name, o.name, sizeof o.name);
        if (!strncmp(id, "490G", 4)) {  // a pair of bus stops inside a hub: pick a side next
          snprintf(o.label, sizeof o.label, "%s (bus stops)", o.name);
          o.needsOptions = true;
        } else if (!strncmp(id, "490", 3)) {  // a bus stop: one side of the road
          const char* towards = "";
          for (JsonObjectConst p : child["additionalProperties"].as<JsonArrayConst>())
            if (!strcmp(p["key"] | "", "Towards")) towards = p["value"] | "";
          const char* letter = child["stopLetter"] | "";
          snprintf(o.label, sizeof o.label, "Stop %s, towards %s", *letter ? letter : "?", *towards ? towards : "?");
        } else {  // a station inside a hub: pick its platforms next
          snprintf(o.label, sizeof o.label, "%s", o.name);
          o.needsOptions = true;
        }
        n++;
      }
      return true;
    });
    if (status != 200) *error = status < 0 ? "offline" : "lookup failed";
    else if (!n) *error = "no stops";
    return n;
  }

  int platforms(const StopChoice& group, const CredValues& c, Fetcher& f, StopChoice* out, int cap,
                const char** error) {
    HttpRequest req;
    snprintf(req.url, sizeof req.url, "%s/StopPoint/%s/Arrivals%s", kApi, group.stop, keyParam(c, '?'));
    int n = 0;
    auto add = [&](const char* route, const char* routeName, const char* platform) {
      for (int i = 0; i < n; i++)
        if (!strcmp(out[i].route, route) && !strcmp(out[i].dir, platform)) return;
      if (n == cap) return;
      StopChoice& o = out[n++];
      copyField(o.stop, sizeof o.stop, group.stop);
      copyField(o.name, sizeof o.name, group.name);
      copyField(o.route, sizeof o.route, route);
      copyField(o.dir, sizeof o.dir, platform);
      if (!*route) snprintf(o.label, sizeof o.label, "All lines and platforms");
      else if (*platform) snprintf(o.label, sizeof o.label, "%s \xC2\xB7 %s", routeName, platform);
      else snprintf(o.label, sizeof o.label, "%s (any platform)", routeName);
    };
    add("", "", "");
    int status = f.fetch(req, [&](ByteSource& body, int) {
      JsonDocument filter;
      JsonObject a = filter.add<JsonObject>();
      a["lineId"] = true;
      a["lineName"] = true;
      a["platformName"] = true;
      JsonDocument doc;
      JsonByteReader reader{body};
      if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc.is<JsonArrayConst>()) {
        *error = "bad reply";
        return false;
      }
      // Group by line, then platform, for a tidy list.
      JsonArrayConst all = doc.as<JsonArrayConst>();
      for (JsonObjectConst first : all) {
        const char* line = first["lineId"] | "";
        bool seen = false;
        for (int i = 1; i < n && !seen; i++) seen = !strcmp(out[i].route, line);
        if (seen) continue;
        for (JsonObjectConst a2 : all)
          if (!strcmp(a2["lineId"] | "", line)) add(line, a2["lineName"] | line, a2["platformName"] | "");
      }
      return true;
    });
    if (status != 200) *error = status < 0 ? "offline" : "lookup failed";
    return n;
  }
};
}  // namespace

char Tfl::sLines_[4][24];
int Tfl::sNumLines_ = 0;

Provider& tflProvider() {
  static Tfl p;
  return p;
}

// For tests.
bool tflParseArrivals(ByteSource& body, const Query& q, int64_t notBefore, Departure* out, int* n, int cap) {
  int seen = 0;
  const char* err = nullptr;
  return Tfl::parseArrivals(body, q, notBefore, out, n, cap, &seen, &err);
}

int tflParseLineStatus(ByteSource& body, ServiceNote* out, int cap) { return Tfl::parseLineStatus(body, out, cap); }
