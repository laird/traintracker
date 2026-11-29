#include "mbta_v3.h"

#include <ArduinoJson.h>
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
    if (!depStr) continue;  // arrival only: the train ends here
    const char* rel = a["schedule_relationship"] | "";
    const char* status = a["status"] | "";
    if (!strcmp(rel, "CANCELLED") || !strcmp(rel, "SKIPPED") || !strcmp(status, "Departed") ||
        !strncmp(status, "Cancel", 6))
      continue;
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
    copyStr(d.status, sizeof d.status, status);
    const char* routeId = p["relationships"]["route"]["data"]["id"] | "";
    if (!net && strlen(routeId) < sizeof d.routeLabel) copyStr(d.routeLabel, sizeof d.routeLabel, routeId);  // "1", "SL1"
    if (net) {
      d.line = (int8_t)lineIndex(*net, routeId);
      if (line >= 0 && d.line != line) continue;
    }

    JsonObjectConst sched = included("schedule", p["relationships"]["schedule"]["data"]["id"]);
    int64_t schedDep = parseIso8601(sched["departure_time"] | (const char*)nullptr);
    if (schedDep) d.delaySec = (int32_t)(d.dep - schedDep);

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
