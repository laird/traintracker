#include "cancellations.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <initializer_list>

namespace {

// Case-insensitive search.
const char* find(const char* s, const char* what) {
  size_t n = strlen(what);
  for (; *s; s++)
    if (!strncasecmp(s, what, n)) return s;
  return nullptr;
}

// "6:37 PM" at p: minutes after midnight, or -1. *end: just after it.
int parseClock(const char* p, const char** end) {
  while (*p == ' ') p++;
  if (!isdigit((unsigned char)*p)) return -1;
  int h = (int)strtol(p, (char**)&p, 10);
  if (*p != ':' || !isdigit((unsigned char)p[1])) return -1;
  int m = (int)strtol(p + 1, (char**)&p, 10);
  while (*p == ' ') p++;
  bool pm = !strncasecmp(p, "pm", 2) || !strncasecmp(p, "p.m.", 4);
  bool am = !strncasecmp(p, "am", 2) || !strncasecmp(p, "a.m.", 4);
  if (!pm && !am) return -1;
  p += !strncasecmp(p + 1, ".m.", 3) ? 4 : 2;
  if (h == 12) h = 0;
  if (pm) h += 12;
  *end = p;
  return h * 60 + m;
}

// A clock time as an instant: the occurrence nearest the alert's start.
int64_t nearest(int minutes, int64_t around) {
  time_t t = (time_t)around;
  struct tm day;
  localtime_r(&t, &day);
  day.tm_hour = minutes / 60;
  day.tm_min = minutes % 60;
  day.tm_sec = 0;
  day.tm_isdst = -1;
  int64_t best = 0;
  for (int d = -1; d <= 1; d++) {
    struct tm x = day;
    x.tm_mday += d;
    x.tm_isdst = -1;
    int64_t v = (int64_t)mktime(&x);
    if (!best || llabs(v - around) < llabs(best - around)) best = v;
  }
  return best;
}

// The words of a station name that identify it: lower case, without
// "station", "st", "transit center" and the like; "phl"/"phila" -> "philadelphia".
int words(const char* s, char out[][16], int max) {
  static const char* const kSkip[] = {"station", "st", "sta", "transit", "center", "ctr", "the", "rail", "railroad"};
  int n = 0;
  while (*s && n < max) {
    while (*s && !isalnum((unsigned char)*s)) s++;
    char w[16];
    int len = 0;
    while (isalnum((unsigned char)*s)) {
      if (len < 15) w[len++] = (char)tolower((unsigned char)*s);
      s++;
    }
    w[len] = 0;
    if (!len) break;
    bool skip = false;
    for (const char* k : kSkip) skip |= !strcmp(w, k);
    if (skip) continue;
    if (!strcmp(w, "phl") || !strcmp(w, "phila")) strcpy(w, "philadelphia");
    strcpy(out[n++], w);
  }
  return n;
}

int overlap(char a[][16], int na, char b[][16], int nb) {
  int k = 0;
  for (int i = 0; i < na; i++)
    for (int j = 0; j < nb; j++)
      if (!strcmp(a[i], b[j])) {
        k++;
        break;
      }
  return k;
}

// The station whose name has the same identifying words (all of one name's
// words in the other's): "Penn Station New York" = "New York Penn Station".
int stationNamed(const NetData& net, const char* name, size_t len) {
  char text[64];
  snprintf(text, sizeof text, "%.*s", (int)(len < sizeof text ? len : sizeof text - 1), name);
  char a[8][16], b[8][16];
  int na = words(text, a, 8);
  if (!na) return -1;
  int best = -1, bestScore = 0;
  for (int s = 0; s < net.numStations; s++)
    for (const char* n : {net.stations[s].name, net.stations[s].shortName}) {
      int nb = words(n, b, 8);
      int k = overlap(a, na, b, nb);
      if (k && (k == na || k == nb) && k > bestScore) {
        best = s;
        bestScore = k;
      }
    }
  return best;
}

// A station name in the text at p: up to a comma, a period or a linking word.
size_t nameLength(const char* p) {
  static const char* const kStops[] = {" scheduled", " is ", " has ", " at ", " will ", " due "};
  size_t n = strcspn(p, ",.;()");
  for (const char* k : kStops) {
    const char* q = find(p, k);
    if (q && (size_t)(q - p) < n) n = (size_t)(q - p);
  }
  while (n && p[n - 1] == ' ') n--;
  return n;
}

// Where and when the train starts -> its last stop and arrival, from the
// timetable at that station.
bool fromOrigin(const NetData& net, int origin, int line, int64_t dep, int* term, int64_t* arr) {
  for (bool inbound : {true, false}) {
    Resolved r;
    r.net = &net;
    r.station = origin;
    r.line = line;
    r.inbound = inbound;
    Departure out[4];
    int n = 0;
    addScheduled(r, (time_t)(dep - 30), out, &n, 4);
    for (int i = 0; i < n; i++)
      if (llabs(out[i].dep - dep) <= 30) {
        *term = out[i].term;
        *arr = out[i].arr;
        return true;
      }
  }
  return false;
}

}  // namespace

bool parseCancellation(const GtfsAlert& a, const NetData& net, Cancellation* out) {
  const char* text = a.header[0] ? a.header : a.description;
  if (!find(text, "cancel")) return false;
  const char* hash = find(text, "train #");
  if (!hash) return false;
  // Only "train #N ... is cancelled": not "train #N will replace cancelled ...".
  const char* p = hash + 7;
  while (*p == ' ') p++;
  Cancellation c;
  size_t k = 0;
  while (isdigit((unsigned char)*p) && k + 1 < sizeof c.train) c.train[k++] = *p++;
  if (!k) return false;
  int64_t around = a.start ? a.start : (int64_t)time(nullptr);
  c.until = a.end;

  // The line, from the alert's route.
  for (int i = 0; i < a.numRoutes && c.line < 0; i++) c.line = lineIndex(net, a.routes[i]);

  // "scheduled to arrive in X at T" / "the T arrival to X"
  const char* q;
  const char* e;
  if ((q = find(text, "arrive in ")) || (q = find(text, "arrive at "))) {
    const char* name = q + 10;
    size_t len = nameLength(name);
    const char* at = find(name, " at ");
    int m = at ? parseClock(at + 4, &e) : -1;
    if (m >= 0) {
      c.term = stationNamed(net, name, len);
      c.termArr = nearest(m, around);
    }
  }
  if (c.term < 0) {
    for (const char* key : {" arrival to ", " arrival at ", " arrival in "}) {
      if (!(q = find(text, key))) continue;
      // the time just before: "the 8:34 PM arrival to ..."
      const char* t = q;
      int back = 0;
      while (t > text && back < 9) t--, back++;
      while (t < q && !isdigit((unsigned char)*t)) t++;
      int m = parseClock(t, &e);
      if (m < 0) continue;
      const char* name = q + strlen(key);
      c.term = stationNamed(net, name, nameLength(name));
      c.termArr = nearest(m, around);
      break;
    }
  }
  // "the T departure from X" / "the T from X": the timetable there gives the rest.
  if (c.term < 0) {
    for (const char* key : {" departure from ", " from "}) {
      if (!(q = find(text, key))) continue;
      const char* t = q;
      int back = 0;
      while (t > text && back < 9) t--, back++;
      while (t < q && !isdigit((unsigned char)*t)) t++;
      int m = parseClock(t, &e);
      if (m < 0) continue;
      const char* name = q + strlen(key);
      int origin = stationNamed(net, name, nameLength(name));
      if (origin < 0) continue;
      int term;
      int64_t arr;
      if (fromOrigin(net, origin, c.line, nearest(m, around), &term, &arr)) {
        c.term = term;
        c.termArr = arr;
      }
      break;
    }
  }
  if (c.term < 0 || !c.termArr) return false;

  // "... due to equipment availability. Please take ..."
  if ((q = find(text, "due to "))) {
    q += 7;
    // Short enough for the round screen: "a signal issue on the Conrail Delair
    // bridge" -> "signal issue" (the where is in the railroad's own alert).
    for (const char* art : {"a ", "an ", "the "})
      if (!strncasecmp(q, art, strlen(art))) q += strlen(art);
    size_t len = strcspn(q, ".;,");
    for (const char* k : {" on ", " at ", " near ", " between ", " in ", " from ", " and "}) {
      const char* w = find(q, k);
      if (w && (size_t)(w - q) < len) len = (size_t)(w - q);
    }
    while (len && q[len - 1] == ' ') len--;
    snprintf(c.reason, sizeof c.reason, "%.*s", (int)len, q);
  }
  *out = c;
  return true;
}

const Cancellation* findCancellation(const Departure& d, const Cancellation* list, int n) {
  for (int i = 0; i < n; i++) {
    const Cancellation& c = list[i];
    // Timetables keep whole minutes and alerts round: allow 2 minutes either way.
    if (d.term != c.term || llabs(d.arr - c.termArr) > 120) continue;
    if (c.line >= 0 && d.line >= 0 && c.line != d.line) continue;
    return &c;
  }
  return nullptr;
}
