#include "service_notes.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <initializer_list>

#include "provider.h"  // providerNow

namespace {

bool has(const char* text, const char* word) {
  size_t n = strlen(word);
  for (const char* p = text; *p; p++)
    if (!strncasecmp(p, word, n)) return true;
  return false;
}

// About one train: "The 9:15pm train from Penn Station ...", "Lowell Line
// Train 3039 (8:45 PM ...)", "NEC train #3961". The live data shows that
// train's own delay or cancellation.
bool aboutOneTrain(const char* text) {
  if (has(text, "train #")) return true;
  for (const char* p = text; *p; p++) {
    if (!strncasecmp(p, "train ", 6) && isdigit((unsigned char)p[6])) return true;
    // "the 9:15pm train", "The 7:22 AM train"
    if (isdigit((unsigned char)*p) && p[1] && (p[1] == ':' || p[2] == ':')) {
      const char* m = strstr(p, "m train");
      const char* M = strstr(p, "M train");
      if ((m && m - p < 10) || (M && M - p < 10)) return true;
    }
  }
  return false;
}

}  // namespace

bool noteFromText(const char* text, ServiceNote* out) {
  if (!text || !*text) return false;
  // Not things that change when to leave.
  for (const char* skip : {"elevator", "escalator", "extra ", "added stop", "shopper", "parking", "schedule on",
                           "weekend schedule", "friday schedule", "holiday schedule", "first four cars",
                           "ticket", "survey"})
    if (has(text, skip)) return false;
  ServiceNote n;
  if (has(text, "suspend") || has(text, "no service") || has(text, "no westbound service") ||
      has(text, "no eastbound service") || has(text, "not running")) {
    snprintf(n.title, sizeof n.title, "Suspended");
    n.priority = 5;
  } else if (has(text, "shuttle") ||
             (has(text, "bus") && (has(text, "replace") || has(text, "instead") || has(text, "substitut")))) {
    snprintf(n.title, sizeof n.title, "Buses");
    n.priority = 4;
  } else if (has(text, "skip") || has(text, "bypass") || has(text, "not stopping") || has(text, "will not stop")) {
    snprintf(n.title, sizeof n.title, "Skipped stops");
    n.priority = 4;
  } else if (has(text, "cancel")) {
    if (aboutOneTrain(text)) return false;
    snprintf(n.title, sizeof n.title, "Cancellations");
    n.priority = 4;
  } else if (has(text, "delay") || has(text, "late") || has(text, "behind schedule")) {
    if (aboutOneTrain(text)) return false;
    snprintf(n.title, sizeof n.title, "Delays");
    n.priority = 3;
  } else if (has(text, "closed") || has(text, "closure")) {
    snprintf(n.title, sizeof n.title, "Closed");
    n.priority = 3;
  } else if (has(text, "single track") || has(text, "detour") || has(text, "diverted")) {
    snprintf(n.title, sizeof n.title, "Service change");
    n.priority = 2;
  } else {
    return false;
  }
  shortenText(n.text, sizeof n.text, text);
  *out = n;
  return true;
}

bool alertConcerns(const GtfsAlert& a, const Resolved& r) {
  if (!r.ok()) return false;
  const NetData& net = *r.net;
  if (a.numStops) {  // about particular stations: only there
    for (int i = 0; i < a.numStops; i++)
      if (stationIndex(net, a.stops[i]) == r.station) return true;
    return false;
  }
  if (!a.numRoutes) return true;  // the whole railroad
  for (int i = 0; i < a.numRoutes; i++) {
    int line = lineIndex(net, a.routes[i]);
    if (line < 0) continue;
    if (r.line >= 0 ? line == r.line : (net.stations[r.station].lines >> line) & 1) return true;
  }
  return false;
}

void addNote(ServiceNote* list, int* n, int cap, const ServiceNote& note) {
  for (int i = 0; i < *n; i++)
    if (!strcmp(list[i].text, note.text)) return;
  int i = *n;
  if (i == cap) {
    if (!cap || list[cap - 1].priority >= note.priority) return;
    i = cap - 1;
  } else {
    (*n)++;
  }
  while (i > 0 && list[i - 1].priority < note.priority) {
    list[i] = list[i - 1];
    i--;
  }
  list[i] = note;
}

void shortenText(char* dst, size_t cap, const char* src) {
  while (*src == ' ') src++;
  size_t len = strlen(src);
  if (len < cap) {
    memcpy(dst, src, len + 1);
  } else {
    size_t cut = cap - 4;
    while (cut > 0 && src[cut] != ' ') cut--;
    if (!cut) cut = cap - 4;
    memcpy(dst, src, cut);
    strcpy(dst + cut, "...");
  }
  // One line: no newlines, and no trailing period.
  for (char* p = dst; *p; p++)
    if (*p == '\n' || *p == '\r') *p = ' ';
  size_t l = strlen(dst);
  bool cut = l >= 3 && !strcmp(dst + l - 3, "...");
  while (!cut && l && (dst[l - 1] == ' ' || dst[l - 1] == '.')) dst[--l] = 0;
}

bool NoteList::due(int everySec) const { return !fetchedAt || providerNow() - fetchedAt >= everySec; }
int NoteList::get(const ServiceNote** out) const {
  *out = list;
  return goodAt && providerNow() - goodAt < 20 * 60 ? n : 0;
}
