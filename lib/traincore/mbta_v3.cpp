#include "mbta_v3.h"

#include "service_notes.h"

#include <ArduinoJson.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace {
// ArduinoJson reads from anything with read() and readBytes().
struct JsonByteReader {
  ByteSource& src;
  int read() { return src.read(); }
  size_t readBytes(char* buf, size_t n) {
    size_t i = 0;
    for (; i < n; i++) {
      int c = src.read();
      if (c < 0) break;
      buf[i] = (char)c;
    }
    return i;
  }
};

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

void copyStr(char* dst, size_t cap, const char* src) {
  if (!src) src = "";
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}

int stationByName(const NetData& net, const char* name) {
  if (!name) return -1;
  for (int i = 0; i < net.numStations; i++)
    if (!strcmp(net.stations[i].name, name)) return i;
  return -1;
}
}  // namespace

int64_t parseIso8601(const char* s) {
  if (!s) return 0;
  int y, mo, d, h, mi, se, n = 0;
  if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &se, &n) != 6) return 0;
  const char* z = s + n;
  if (*z == '.')  // fractional seconds
    while (*++z >= '0' && *z <= '9') {
    }
  int offset = 0;
  if (*z == '+' || *z == '-') {
    int oh, om;
    if (sscanf(z + 1, "%2d:%2d", &oh, &om) != 2) return 0;
    offset = (oh * 60 + om) * 60 * (*z == '-' ? -1 : 1);
  } else if (*z != 'Z') {
    return 0;
  }
  return daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - offset;
}

bool mbtaUrl(const char* stop, const char* routes, const char* routeType, int directionId, char* out, size_t cap) {
  char extra[96] = "";
  size_t e = 0;
  if (routes && *routes) {
    e += snprintf(extra + e, sizeof extra - e, "&filter%%5Broute%%5D=%s", routes);
    for (char* c = extra; *c; c++)
      if (*c == '|') *c = ',';  // several route ids: MBTA takes a comma list
  }
  if (routeType && *routeType && e < sizeof extra)
    e += snprintf(extra + e, sizeof extra - e, "&filter%%5Broute_type%%5D=%s", routeType);
  if (directionId >= 0 && e < sizeof extra)
    snprintf(extra + e, sizeof extra - e, "&filter%%5Bdirection_id%%5D=%d", directionId);
  int n = snprintf(out, cap,
                   "https://api-v3.mbta.com/predictions?filter%%5Bstop%%5D=%s%s&include=trip,schedule,stop"
                   "&sort=departure_time"
                   "&fields%%5Bprediction%%5D=departure_time,status,schedule_relationship,direction_id"
                   "&fields%%5Btrip%%5D=headsign&fields%%5Bschedule%%5D=departure_time"
                   "&fields%%5Bstop%%5D=platform_code&page%%5Blimit%%5D=10",
                   stop, extra);
  return n > 0 && (size_t)n < cap;
}

bool mbtaPredictionsUrl(const Resolved& q, char* out, size_t cap) {
  if (!q.ok()) return false;
  const NetData& net = *q.net;
  int dir = q.inbound ? net.inboundDirectionId : 1 - net.inboundDirectionId;
  return mbtaUrl(net.stations[q.station].id, q.line >= 0 ? net.lines[q.line].id : "", "2", dir, out, cap);
}

MbtaResult parseMbtaPredictions(ByteSource& src, const Resolved& q, int64_t notBefore, Departure* out, int* n,
                                int cap) {
  if (!q.ok()) {
    MbtaResult res;
    res.error = "bad query";
    return res;
  }
  int want = q.inbound ? q.net->inboundDirectionId : 1 - q.net->inboundDirectionId;
  return parseMbtaPredictions(src, q.net, q.line, want, notBefore, out, n, cap);
}

MbtaResult parseMbtaPredictions(ByteSource& src, const NetData* net, int line, int wantDirection, int64_t notBefore,
                                Departure* out, int* n, int cap) {
  MbtaResult res;
  JsonDocument filter;
  JsonObject fd = filter["data"].add<JsonObject>();
  fd["id"] = true;
  fd["attributes"]["departure_time"] = true;
  fd["attributes"]["status"] = true;
  fd["attributes"]["schedule_relationship"] = true;
  fd["attributes"]["direction_id"] = true;
  for (const char* rel : {"trip", "schedule", "stop", "route"}) fd["relationships"][rel]["data"]["id"] = true;
  JsonObject fi = filter["included"].add<JsonObject>();
  fi["id"] = true;
  fi["type"] = true;
  fi["attributes"]["headsign"] = true;
  fi["attributes"]["departure_time"] = true;
  fi["attributes"]["platform_code"] = true;
  filter["errors"] = true;

  JsonDocument doc;
  JsonByteReader reader{src};
  DeserializationError err = deserializeJson(doc, reader, DeserializationOption::Filter(filter));
  if (err) {
    res.error = "bad JSON";
    return res;
  }
  if (!doc["errors"].isNull()) {
    res.error = "API error";
    return res;
  }
  // A filtered parse accepts anything (an HTML error page reads as empty):
  // insist on the expected shape.
  if (!doc["data"].is<JsonArrayConst>()) {
    res.error = "bad reply";
    return res;
  }

  auto included = [&](const char* type, const char* id) -> JsonObjectConst {
    if (id)
      for (JsonObjectConst inc : doc["included"].as<JsonArrayConst>())
        if (!strcmp(inc["type"] | "", type) && !strcmp(inc["id"] | "", id)) return inc["attributes"];
    return JsonObjectConst();
  };

  for (JsonObjectConst p : doc["data"].as<JsonArrayConst>()) {
    res.predictions++;
    JsonObjectConst a = p["attributes"];
    const char* depStr = a["departure_time"];
    const char* rel = a["schedule_relationship"] | "";
    const char* status = a["status"] | "";
    if (!strcmp(status, "Departed")) continue;
    // Cancelled, or not stopping here: no predicted time, but the schedule
    // says when it would have left. Kept, marked, for the screen to explain.
    bool called = !strcmp(rel, "CANCELLED") || !strcmp(rel, "SKIPPED") || !strncmp(status, "Cancel", 6);
    JsonObjectConst schedule = included("schedule", p["relationships"]["schedule"]["data"]["id"]);
    if (called && !depStr) depStr = schedule["departure_time"];
    if (!depStr) continue;  // arrival only: the train ends here
    if (wantDirection >= 0 && !a["direction_id"].isNull() && (int)a["direction_id"] != wantDirection) continue;

    Departure d;
    d.dep = parseIso8601(depStr);
    if (!d.dep || d.dep < notBefore) continue;
    d.live = true;
    const char* tripId = p["relationships"]["trip"]["data"]["id"] | "";
    copyStr(d.trip, sizeof d.trip, tripId);
    bool dup = false;  // a trip can be listed once per route it belongs to
    for (int i = 0; i < *n && !dup; i++) dup = out[i].live && !strcmp(out[i].trip, d.trip);
    if (dup) continue;
    copyStr(d.status, sizeof d.status, !strcmp(rel, "SKIPPED") ? "Skips this stop" : status);
    d.cancelled = called;
    const char* routeId = p["relationships"]["route"]["data"]["id"] | "";
    if (!net && strlen(routeId) < sizeof d.routeLabel) copyStr(d.routeLabel, sizeof d.routeLabel, routeId);  // "1", "SL1"
    if (net) {
      d.line = (int8_t)lineIndex(*net, routeId);
      if (line >= 0 && d.line != line) continue;
    }

    int64_t schedDep = parseIso8601(schedule["departure_time"] | (const char*)nullptr);
    if (schedDep && !called) d.delaySec = (int32_t)(d.dep - schedDep);

    JsonObjectConst stop = included("stop", p["relationships"]["stop"]["data"]["id"]);
    copyStr(d.track, sizeof d.track, stop["platform_code"] | "");

    const char* headsign = included("trip", tripId)["headsign"] | "";
    int term = net ? stationByName(*net, headsign) : -1;
    if (term >= 0) {
      d.term = (uint8_t)term;
      copyStr(d.dest, sizeof d.dest, net->stations[term].shortName);
    } else {
      copyStr(d.dest, sizeof d.dest, headsign);
    }
    insertSorted(out, n, cap, d);
  }
  res.ok = true;
  return res;
}

bool mbtaAlertsUrl(const char* routes, char* out, size_t cap) {
  int n = snprintf(out, cap,
                   "https://api-v3.mbta.com/alerts?filter%%5Broute%%5D=%s&filter%%5Bdatetime%%5D=NOW"
                   "&fields%%5Balert%%5D=effect,severity,short_header,header,informed_entity",
                   routes);
  return n > 0 && (size_t)n < cap;
}

namespace {
// MBTA alert effects riders need before leaving: title and priority; the
// rest (elevators, parking, notices ...) are left out.
struct Effect {
  const char* name;
  const char* title;
  int priority;
  bool stopOnly;  // matters only at the stops it names
};
const Effect kEffects[] = {
    {"SUSPENSION", "Suspended", 5, false},     {"SHUTTLE", "Buses", 4, false},
    {"CANCELLATION", "Cancellations", 4, false}, {"STATION_CLOSURE", "Closed", 4, true},
    {"STOP_CLOSURE", "Stop closed", 4, true},  {"DELAY", "Delays", 3, false},
    {"DETOUR", "Detour", 3, false},            {"SNOW_ROUTE", "Snow route", 3, false},
    {"STOP_MOVE", "Stop moved", 3, true},      {"SERVICE_CHANGE", "Service change", 2, false},
    {"TRACK_CHANGE", "Track change", 2, true},
};

bool inList(const char* list, const char* id) {  // id in a comma-separated list
  size_t n = strlen(id);
  for (const char* p = list; p && *p;) {
    const char* comma = strchr(p, ',');
    size_t len = comma ? (size_t)(comma - p) : strlen(p);
    if (len == n && !strncmp(p, id, n)) return true;
    p = comma ? comma + 1 : nullptr;
  }
  return false;
}
}  // namespace

int parseMbtaAlerts(ByteSource& src, const char* routes, const char* stop, const char* line, ServiceNote* out,
                    int cap, const char** error) {
  JsonDocument filter;
  JsonObject fa = filter["data"].add<JsonObject>()["attributes"].to<JsonObject>();
  for (const char* k : {"effect", "severity", "short_header", "header"}) fa[k] = true;
  JsonObject fe = fa["informed_entity"].add<JsonObject>();
  fe["route"] = true;
  fe["stop"] = true;
  filter["errors"] = true;
  JsonDocument doc;
  JsonByteReader reader{src};
  if (deserializeJson(doc, reader, DeserializationOption::Filter(filter)) || !doc["data"].is<JsonArrayConst>()) {
    *error = "bad reply";
    return -1;
  }
  int n = 0;
  for (JsonObjectConst al : doc["data"].as<JsonArrayConst>()) {
    JsonObjectConst a = al["attributes"];
    const Effect* e = nullptr;
    for (const Effect& x : kEffects)
      if (!strcmp(x.name, a["effect"] | "")) e = &x;
    if (!e) continue;
    int severity = a["severity"] | 0;
    // Which of its entities are about our routes, and are any about our stop?
    bool route = false, atStop = false, anyStop = false;
    for (JsonObjectConst ent : a["informed_entity"].as<JsonArrayConst>()) {
      const char* r = ent["route"] | "";
      if (*r && !inList(routes, r)) continue;
      route = true;
      const char* s = ent["stop"] | "";
      if (*s) {
        anyStop = true;
        if (!strcmp(s, stop)) atStop = true;
      }
    }
    if (!route) continue;
    if ((e->stopOnly || anyStop) && !atStop) continue;  // elsewhere on the line
    if (severity < 3 && !atStop) continue;              // minor, and not here
    const char* text = a["short_header"] | "";
    if (!*text) text = a["header"] | "";
    // One train running late or cancelled: the predictions show that train.
    if ((!strcmp(e->name, "DELAY") || !strcmp(e->name, "CANCELLATION")) && strstr(text, "Train ")) continue;
    ServiceNote note;
    snprintf(note.title, sizeof note.title, "%s", e->title);
    snprintf(note.line, sizeof note.line, "%s", line);
    shortenText(note.text, sizeof note.text, text);
    note.priority = e->priority;
    addNote(out, &n, cap, note);
  }
  return n;
}
