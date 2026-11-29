#include "store.h"

#include <Preferences.h>

namespace {
const char* kNs = "traintracker";
}

void loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin(kNs, true)) return;  // nothing saved yet: keep defaults
  if (p.isKey("ssid")) p.getString("ssid", s.ssid, sizeof s.ssid);
  if (p.isKey("pass")) p.getString("pass", s.password, sizeof s.password);
  if (p.isKey("njtUser")) p.getString("njtUser", s.njtUser, sizeof s.njtUser);
  if (p.isKey("njtPass")) p.getString("njtPass", s.njtPassword, sizeof s.njtPassword);
  // (Keys differ from older firmware, which stored numbers under "stop"/"route".)
  if (p.isKey("agency")) p.getString("agency", s.query.agency, sizeof s.query.agency);
  if (p.isKey("stopid")) p.getString("stopid", s.query.stop, sizeof s.query.stop);
  if (p.isKey("routeid")) p.getString("routeid", s.query.route, sizeof s.query.route);
  s.query.inbound = p.getBool("inbound", s.query.inbound);
  Timing& t = s.timing;
  t.tooLate = p.getUChar("tooLate", t.tooLate);
  t.leaveFrom = p.getUChar("leaveFrom", t.leaveFrom);
  t.leaveTo = p.getUChar("leaveTo", t.leaveTo);
  t.getReady = p.getUChar("getReady", t.getReady);
  t.lateRing = p.getUChar("lateRing", t.lateRing);
  t.normalize();
  p.end();
}

void saveSettings(const Settings& s) {
  Preferences p;
  p.begin(kNs, false);
  p.putString("ssid", s.ssid);
  p.putString("pass", s.password);
  p.putString("njtUser", s.njtUser);
  p.putString("njtPass", s.njtPassword);
  p.putString("agency", s.query.agency);
  p.putString("stopid", s.query.stop);
  p.putString("routeid", s.query.route);
  p.putBool("inbound", s.query.inbound);
  p.putUChar("tooLate", s.timing.tooLate);
  p.putUChar("leaveFrom", s.timing.leaveFrom);
  p.putUChar("leaveTo", s.timing.leaveTo);
  p.putUChar("getReady", s.timing.getReady);
  p.putUChar("lateRing", s.timing.lateRing);
  p.end();
}
