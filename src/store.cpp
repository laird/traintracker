#include "store.h"

#include <Preferences.h>

namespace {
const char* kNs = "traintracker";
}

void loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin(kNs, true)) return;  // nothing saved yet: keep defaults
  p.getString("ssid", s.ssid, sizeof s.ssid);
  p.getString("pass", s.password, sizeof s.password);
  s.query.originStop = p.getUShort("stop", s.query.originStop);
  s.query.route = p.getUChar("route", s.query.route);
  s.query.inbound = p.getBool("inbound", s.query.inbound);
  s.bands.red = p.getUChar("red", s.bands.red);
  s.bands.green = p.getUChar("green", s.bands.green);
  s.minMinutes = p.getUChar("min", s.minMinutes);
  p.end();
}

void saveSettings(const Settings& s) {
  Preferences p;
  p.begin(kNs, false);
  p.putString("ssid", s.ssid);
  p.putString("pass", s.password);
  p.putUShort("stop", s.query.originStop);
  p.putUChar("route", s.query.route);
  p.putBool("inbound", s.query.inbound);
  p.putUChar("red", s.bands.red);
  p.putUChar("green", s.bands.green);
  p.putUChar("min", s.minMinutes);
  p.end();
}
