#include "settings.h"

#include <stdlib.h>
#include <string.h>

#include "network.h"
#include "provider.h"

namespace {
void copyStr(char* dst, size_t cap, const char* src) {
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}

// "12" -> 12, clamped to 0..255; anything else -> 0.
uint8_t minutes(const char* v) {
  int n = atoi(v);
  return (uint8_t)(n < 0 ? 0 : n > 255 ? 255 : n);
}
struct CredTable {
  const CredField* fields[kMaxCredFields];
  int n = 0;
  CredTable() {
    for (int i = 0; i < numProviders(); i++) {
      const CredField* f;
      int m = providerAt(i).credFields(&f);
      for (int j = 0; j < m; j++) {
        bool dup = false;  // shared between providers (e.g. the MBTA key)
        for (int k = 0; k < n && !dup; k++) dup = !strcmp(fields[k]->key, f[j].key);
        if (!dup && n < kMaxCredFields) fields[n++] = &f[j];
      }
    }
  }
};
const CredTable& credTable() {
  static CredTable t;
  return t;
}
}  // namespace

int numCredFields() { return credTable().n; }
const CredField& credFieldAt(int i) { return *credTable().fields[i]; }
int credFieldIndex(const char* key) {
  for (int i = 0; i < credTable().n; i++)
    if (!strcmp(credTable().fields[i]->key, key)) return i;
  return -1;
}

CredValues credsFor(const Settings& s, const Provider& p) {
  CredValues v;
  const CredField* f;
  int m = p.credFields(&f);
  for (int j = 0; j < m && j < 4; j++) {
    int i = credFieldIndex(f[j].key);
    if (i >= 0) v.v[j] = s.creds[i];
  }
  return v;
}

void applyFormField(Settings& s, const char* key, const char* value) {
  if (!strcmp(key, "ssid")) {
    if (strcmp(s.ssid, value) != 0) s.password[0] = 0;  // new network: don't reuse the old password
    copyStr(s.ssid, sizeof s.ssid, value);
  } else if (credFieldIndex(key) >= 0) {
    int i = credFieldIndex(key);
    if (*value || !credFieldAt(i).secret) copyStr(s.creds[i], sizeof s.creds[i], value);  // blank secret = keep
  } else if (!strcmp(key, "password")) {
    if (*value) copyStr(s.password, sizeof s.password, value);  // blank = keep the saved one
  }
  else if (!strcmp(key, "city")) copyStr(s.city, sizeof s.city, value);
  else if (!strcmp(key, "agency")) copyStr(s.query.agency, sizeof s.query.agency, value);
  else if (!strcmp(key, "stop")) copyStr(s.query.stop, sizeof s.query.stop, value);
  else if (!strcmp(key, "stop_name")) copyStr(s.query.stopName, sizeof s.query.stopName, value);
  else if (!strcmp(key, "dirf")) copyStr(s.query.dir, sizeof s.query.dir, value);
  else if (!strcmp(key, "route")) copyStr(s.query.route, sizeof s.query.route, value);
  else if (!strcmp(key, "dir")) s.query.inbound = strcmp(value, "out") != 0;
  else if (!strcmp(key, "too_late")) s.timing.tooLate = minutes(value);
  else if (!strcmp(key, "leave_from")) s.timing.leaveFrom = minutes(value);
  else if (!strcmp(key, "leave_to")) s.timing.leaveTo = minutes(value);
  else if (!strcmp(key, "get_ready")) s.timing.getReady = minutes(value);
  else if (!strcmp(key, "late_ring")) s.timing.lateRing = minutes(value);
}

const char* validateSettings(Settings& s) {
  s.timing.normalize();
  if (!cityByKey(s.city)) return "Please pick a city.";
  if (!s.query.agency[0] || !s.query.stop[0]) {
    // No stop yet: fine -- it is picked once the tracker is online (searching
    // buses, London, or a downloaded timetable needs the internet).
    s.query.stop[0] = 0;
    return s.hasWifi() ? nullptr : "Please pick a Wi-Fi network.";
  }
  const Provider* p = providerByKey(s.query.agency);
  if (!p) return "Please pick a station or stop.";
  if (strcmp(p->cityKey(), s.city)) copyStr(s.city, sizeof s.city, p->cityKey());  // the stop decides
  if (p->timetable()) {
    // A railroad choice carries "in"/"out" (toward the city or away).
    if (!strcmp(s.query.dir, "out")) s.query.inbound = false;
    else if (!strcmp(s.query.dir, "in")) s.query.inbound = true;
    s.query.dir[0] = 0;
    if (resolve(s.query).station < 0) return "Please pick a station.";
    s.query.routeName[0] = 0;
    if (!queryValid(s.query)) s.query.route[0] = 0;  // line doesn't stop there: watch every line
    Resolved r = resolve(s.query);
    if (r.line >= 0) copyStr(s.query.routeName, sizeof s.query.routeName, r.net->lines[r.line].name);
    copyStr(s.query.stopName, sizeof s.query.stopName, resolve(s.query).net->stations[resolve(s.query).station].name);
  }
  if (!s.hasWifi()) return "Please pick a Wi-Fi network.";
  return nullptr;
}

bool wifiQrText(const char* ssid, const char* password, char* out, size_t cap) {
  size_t n = 0;
  auto put = [&](char c) {
    if (n + 1 < cap) out[n] = c;
    n++;
  };
  auto puts_ = [&](const char* s) { while (*s) put(*s++); };
  auto escaped = [&](const char* s) {
    for (; *s; s++) {
      if (strchr("\\;,:\"", *s)) put('\\');
      put(*s);
    }
  };
  puts_("WIFI:T:");
  puts_(password && *password ? "WPA" : "nopass");
  puts_(";S:");
  escaped(ssid);
  if (password && *password) {
    puts_(";P:");
    escaped(password);
  }
  puts_(";;");
  if (cap) out[n < cap ? n : cap - 1] = 0;
  return n < cap;
}
