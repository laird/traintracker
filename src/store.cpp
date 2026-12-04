#include "store.h"

#include <Preferences.h>

#include "provider.h"

namespace {
const char* kNs = "traintracker";
}

void loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin(kNs, true)) return;  // nothing saved yet: keep defaults
  if (p.isKey("ssid")) p.getString("ssid", s.ssid, sizeof s.ssid);
  if (p.isKey("pass")) p.getString("pass", s.password, sizeof s.password);
  for (int i = 0; i < numCredFields(); i++) {  // API logins and keys, by field key
    const char* k = credFieldAt(i).key;
    if (p.isKey(k)) p.getString(k, s.creds[i], sizeof s.creds[i]);
  }
  if (p.isKey("city")) p.getString("city", s.city, sizeof s.city);
  if (p.isKey("stopName")) p.getString("stopName", s.query.stopName, sizeof s.query.stopName);
  if (p.isKey("dirf")) p.getString("dirf", s.query.dir, sizeof s.query.dir);
  // (Keys differ from older firmware, which stored numbers under "stop"/"route".)
  if (p.isKey("agency")) p.getString("agency", s.query.agency, sizeof s.query.agency);
  if (p.isKey("stopid")) p.getString("stopid", s.query.stop, sizeof s.query.stop);
  if (p.isKey("routeid")) p.getString("routeid", s.query.route, sizeof s.query.route);
  if (p.isKey("routeName")) p.getString("routeName", s.query.routeName, sizeof s.query.routeName);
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
  for (int i = 0; i < numCredFields(); i++) p.putString(credFieldAt(i).key, s.creds[i]);
  p.putString("city", s.city);
  p.putString("stopName", s.query.stopName);
  p.putString("dirf", s.query.dir);
  p.putString("agency", s.query.agency);
  p.putString("stopid", s.query.stop);
  p.putString("routeid", s.query.route);
  p.putString("routeName", s.query.routeName);
  p.putBool("inbound", s.query.inbound);
  p.putUChar("tooLate", s.timing.tooLate);
  p.putUChar("leaveFrom", s.timing.leaveFrom);
  p.putUChar("leaveTo", s.timing.leaveTo);
  p.putUChar("getReady", s.timing.getReady);
  p.putUChar("lateRing", s.timing.lateRing);
  p.end();
}

namespace {
class NvsProviderStore : public ProviderStore {
 public:
  bool get(const char* key, char* out, size_t cap) override {
    Preferences p;
    if (!p.begin("provider", true)) return false;
    bool ok = p.isKey(key) && p.getString(key, out, cap) > 0;
    p.end();
    return ok;
  }
  void put(const char* key, const char* value) override {
    Preferences p;
    p.begin("provider", false);
    p.putString(key, value);
    p.end();
  }
};
}  // namespace

ProviderStore& nvsProviderStore() {
  static NvsProviderStore s;
  return s;
}
