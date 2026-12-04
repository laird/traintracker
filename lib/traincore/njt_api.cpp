#include "njt_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "njt.h"
#include "providers/providers.h"  // readBody

namespace {

const char* const kNames[] = {"RailData", "Rail GTFS", "Bus data", "Bus GTFS"};
const char* const kKeys[] = {"rail", "railgtfs", "bus", "busgtfs"};
const char* const kBases[] = {
    "https://raildata.njtransit.com/api/TrainData/",
    "https://raildata.njtransit.com/api/GTFSRT/",
    "https://pcsdata.njtransit.com/api/BUSDV2/",
    "https://pcsdata.njtransit.com/api/GTFS/",
};
const char* const kLogin[] = {"getToken", "getToken", "authenticateUser", "authenticateUser"};
// Prefix of what's kept across restarts (NVS keys are at most 15 characters).
// Rail GTFS keeps the names it had before the other APIs were added.
const char* const kStoreKey[] = {"njtRd", "njt", "njtBus", "njtBg"};

// From NJ Transit's Swagger pages and reference PDFs (Dec 2026).
const NjtEndpoint kEndpoints[] = {
    // RailData ("TrainData"): departure boards and train details. 40,000 calls a day.
    {kNjtRailData, "isValidToken", "", false, "Is the token still good? (counts toward the 10 logins a day)"},
    {kNjtRailData, "getStationList", "", false, "All stations: 2-letter code and name"},
    {kNjtRailData, "getStationMSG", "station,line", false, "Station and line messages (advisories)"},
    {kNjtRailData, "getStationSchedule", "station,NJTOnly", false,
     "27 hours of schedule for a station, or all (5 calls a day)"},
    {kNjtRailData, "getTrainSchedule", "station", false, "Departure board: trains leaving a station, with stops"},
    {kNjtRailData, "getTrainSchedule19Rec", "station,line", false,
     "The next 19 departures from a station: track, status, seconds late"},
    {kNjtRailData, "getTrainStopList", "train", false, "Every stop of one train, with times and status"},
    {kNjtRailData, "getVehicleData", "", false, "Where each train is"},
    // Rail GTFS: the schedule and GTFS-realtime feeds. Unlimited.
    {kNjtRailGtfs, "isValidToken", "", false, "Is the token still good? (counts toward the 10 logins a day)"},
    {kNjtRailGtfs, "getGTFS", "", true, "The rail schedule (GTFS zip, ~3 MB)"},
    {kNjtRailGtfs, "getAlerts", "", true, "Service alerts (GTFS-realtime)"},
    {kNjtRailGtfs, "getTripUpdates", "", true, "Live train times, delays and tracks (GTFS-realtime)"},
    {kNjtRailGtfs, "getVehiclePositions", "", true, "Train positions (GTFS-realtime)"},
    // Bus data ("BUSDV2"): bus departure boards.
    {kNjtBusData, "getServerTime", "", false, "NJ Transit's clock"},
    {kNjtBusData, "getLocations", "mode", false, "Terminals and major stops"},
    {kNjtBusData, "getBusRoutes", "mode", false, "All bus routes"},
    {kNjtBusData, "getBusDirectionsData", "route", false, "A route's directions"},
    {kNjtBusData, "getStops", "route,direction,namecontains", false, "A route's stops, optionally by name"},
    {kNjtBusData, "getRouteTrips", "location,route", false, "Trips of a route from a terminal"},
    {kNjtBusData, "getStopName", "stopnum", false, "A stop's name from its number"},
    {kNjtBusData, "getBusLocationsData", "route,direction,lat,lon,radius,mode", false, "Stops near a place"},
    {kNjtBusData, "getBusDV", "stop,direction,route,IP,minutesRequested,maxVariants,sortMode", false,
     "Departure board for a stop: the next buses, live"},
    {kNjtBusData, "getTripStops", "timing_point_id,sched_dep_time,internal_trip_number", false,
     "Every stop of one bus trip"},
    {kNjtBusData, "getVehicleLocations", "lat,lon,radius,mode", false, "Buses near a place"},
    // Bus GTFS: the schedule and GTFS-realtime feeds.
    {kNjtBusGtfs, "getGTFS", "", true, "The bus schedule (GTFS zip)"},
    {kNjtBusGtfs, "getAlerts", "", true, "Bus service alerts (GTFS-realtime)"},
    {kNjtBusGtfs, "getTripUpdates", "", true, "Live bus times (GTFS-realtime)"},
    {kNjtBusGtfs, "getVehiclePositions", "", true, "Bus positions (GTFS-realtime)"},
};
const int kNumEndpoints = sizeof kEndpoints / sizeof kEndpoints[0];

// Why the last login failed, as kept across restarts.
const char* const kFailNames[] = {nullptr, "login refused", "unknown user ID", "login missing", "daily limit", "offline",
                                  "login HTTP error", "bad reply"};
const int kNumFailNames = sizeof kFailNames / sizeof kFailNames[0];
int failCode(const char* error) {
  for (int i = 1; i < kNumFailNames; i++)
    if (error && !strcmp(error, kFailNames[i])) return i;
  return error ? 6 : 0;
}
bool refusal(int code) { return code >= 1 && code <= 3; }  // NJ Transit said no to this login

// Start of tomorrow, local time (NJ Transit resets its daily counts at midnight).
time_t nextMidnight(time_t now) {
  struct tm lt;
  localtime_r(&now, &lt);
  lt.tm_hour = lt.tm_min = lt.tm_sec = 0;
  lt.tm_mday += 1;
  lt.tm_isdst = -1;
  return mktime(&lt);
}

bool invalidToken(const char* body) { return strstr(body, "nvalid token") || strstr(body, "nvalid Token"); }

}  // namespace

const char* njtApiName(NjtApi api) { return kNames[api]; }
const char* njtApiKey(NjtApi api) { return kKeys[api]; }
const char* njtApiBase(NjtApi api) { return kBases[api]; }
const char* njtLoginCall(NjtApi api) { return kLogin[api]; }
int njtNumEndpoints() { return kNumEndpoints; }
const NjtEndpoint& njtEndpointAt(int i) { return kEndpoints[i]; }
const NjtEndpoint* njtEndpoint(NjtApi api, const char* name) {
  for (const NjtEndpoint& e : kEndpoints)
    if (e.api == api && !strcmp(e.name, name)) return &e;
  return nullptr;
}
bool njtApiByKey(const char* key, NjtApi* out) {
  for (int i = 0; i < kNumNjtApis; i++)
    if (!strcmp(kKeys[i], key)) {
      *out = (NjtApi)i;
      return true;
    }
  return false;
}

const char* njtLoginMessage(const char* err) {
  if (!err) return "NJ Transit didn't accept the login.";
  if (!strcmp(err, "login refused"))
    return "NJ Transit refused the user ID or password. If you registered recently, your account may not be "
           "approved yet: wait for NJ Transit's approval email (ours took 4\u00bd days), then press Check login. "
           "Otherwise check the password: sign in on NJ Transit's developer site to test it, or reset it there. "
           "The tracker won't try this login again by itself.";
  if (!strcmp(err, "unknown user ID"))
    return "NJ Transit doesn't know that user ID. Use your developer user ID (like LAIRD), not your email address. "
           "If you registered recently, the account may not be set up yet: wait for the approval email. "
           "The tracker won't try this login again by itself.";
  if (!strcmp(err, "daily limit"))
    return "NJ Transit's 10 logins for today are used up. They reset at midnight; the tracker tries once after that.";
  if (!strcmp(err, "login limit"))
    return "The tracker has used its 6 logins for the last 24 hours, leaving NJ Transit's other 4 for you. Try later.";
  if (!strcmp(err, "login wait")) return "The tracker logged in a moment ago. Try again in a minute.";
  if (!strcmp(err, "offline")) return "Couldn't reach NJ Transit: is the tracker online?";
  if (!strcmp(err, "login missing")) return "Enter your NJ Transit user ID and password.";
  return "NJ Transit didn't accept the login (an unexpected reply).";
}

NjtSession::NjtSession(NjtApi api) : api_(api) {}

void NjtSession::key(char* out, size_t cap, const char* what) const {
  snprintf(out, cap, "%s%s", kStoreKey[api_], what);
}

const char* NjtSession::lastError() const { return failCode_ ? kFailNames[failCode_] : nullptr; }

void NjtSession::forget() {
  token_[0] = 0;
  failCode_ = 0;
  lastFail_ = 0;
  restored_ = false;
  account_ = 0;
  numLogins_ = 0;
  fails_ = 0;
  nextTry_ = 0;
}

void NjtSession::setToken(const char* t) {
  snprintf(token_, sizeof token_, "%s", t);
  char k[16];
  key(k, sizeof k, "Token");
  if (ProviderStore* s = providerStore()) s->put(k, t);
}

// After a restart: the token and login history from flash.
void NjtSession::restore() {
  if (restored_) return;
  restored_ = true;
  ProviderStore* s = providerStore();
  if (!s) return;
  char k[16];
  key(k, sizeof k, "Token");
  s->get(k, token_, sizeof token_);
  key(k, sizeof k, "Logins");
  char h[140] = "";
  if (!s->get(k, h, sizeof h)) return;
  // "nextTry fails lastFail failCode t1 t2 ...": earliest next login (-1 =
  // only when asked), failures in a row, when and why the last one failed,
  // recent login times.
  char* end;
  const char* p = h;
  nextTry_ = (time_t)strtoll(p, &end, 10);
  p = end;
  fails_ = (int)strtol(p, &end, 10);
  p = end;
  lastFail_ = (time_t)strtoll(p, &end, 10);
  p = end;
  failCode_ = (int)strtol(p, &end, 10);
  if (failCode_ < 0 || failCode_ >= kNumFailNames) failCode_ = 0;
  p = end;
  numLogins_ = 0;
  while (numLogins_ < kMaxLoginsPerDay) {
    long long t = strtoll(p, &end, 10);
    if (end == p) break;
    logins_[numLogins_++] = (time_t)t;
    p = end;
  }
}

void NjtSession::saveHistory() {
  ProviderStore* s = providerStore();
  if (!s) return;
  char h[140], k[16];
  int n = snprintf(h, sizeof h, "%lld %d %lld %d", (long long)nextTry_, fails_, (long long)lastFail_, failCode_);
  for (int i = 0; i < numLogins_ && n < (int)sizeof h; i++)
    n += snprintf(h + n, sizeof h - n, " %lld", (long long)logins_[i]);
  key(k, sizeof k, "Logins");
  s->put(k, h);
}

// A different user ID or password (changed on the setup page): start afresh,
// without waiting out the old login's failures. Kept as a hash, not the login.
void NjtSession::checkAccount(const CredValues& c) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 2; i++)
    for (const char* p = c[i]; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  if (h == account_) return;
  bool known = account_ != 0;
  account_ = h;
  ProviderStore* s = providerStore();
  char stored[12] = "", now[12], k[16];
  snprintf(now, sizeof now, "%08lx", (unsigned long)h);
  key(k, sizeof k, "Account");
  if (s) s->get(k, stored, sizeof stored);
  if (!strcmp(stored, now)) return;
  if (s) s->put(k, now);
  if (!known && (!s || !stored[0])) return;  // first time this login is seen
  setToken("");
  fails_ = 0;
  nextTry_ = 0;
  failCode_ = 0;
  saveHistory();
}

bool NjtSession::ensureToken(const CredValues& c, Fetcher& f, const char** error, bool now) {
  if (!c[0][0] || !c[1][0]) {
    *error = "login missing";
    return false;
  }
  if (!token_[0]) restore();
  checkAccount(c);
  return token_[0] || login(c, f, error, now);
}

// Exchange the login for a token, within the limits:
//  * at most kMaxLoginsPerDay in any 24 hours (NJ Transit allows 10 a day);
//  * at least 10 minutes apart (1 minute when someone presses "Check login");
//  * after NJ Transit refuses the login (wrong password, unknown user ID, or
//    an account not approved yet): never again by itself. The person enters
//    a new login, or presses "Check login" once the approval email arrives;
//  * after NJ Transit's own daily limit: not before midnight;
//  * after other failures (offline, server trouble): 20, 40, 80 ... minutes, up to 6 hours.
bool NjtSession::login(const CredValues& c, Fetcher& f, const char** error, bool now) {
  time_t t = providerNow();
  int recent = 0;
  for (int i = 0; i < numLogins_; i++) recent += t - logins_[i] < 86400;
  if (recent >= kMaxLoginsPerDay) {
    *error = "login limit";
    return false;
  }
  bool dailyBlocked = failCode_ == 4 && nextTry_ > t;  // NJ Transit's own daily limit
  if (dailyBlocked || (!now && (nextTry_ == -1 || nextTry_ > t))) {
    *error = nextTry_ == -1 || dailyBlocked ? kFailNames[failCode_] : "login wait";
    return false;
  }
  time_t gap = now ? 60 : 600;
  if (numLogins_ && t - logins_[numLogins_ - 1] < gap) {
    *error = "login wait";
    return false;
  }
  if (numLogins_ == kMaxLoginsPerDay) {
    memmove(logins_, logins_ + 1, sizeof logins_[0] * (kMaxLoginsPerDay - 1));
    numLogins_--;
  }
  logins_[numLogins_++] = t ? t : 1;

  static char body[400];
  const char* names[] = {"username", "password"};
  const char* values[] = {c[0], c[1]};
  HttpRequest req;
  snprintf(req.url, sizeof req.url, "%s%s", kBases[api_], kLogin[api_]);
  req.method = "POST";
  req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
  req.body = body;
  req.bodyLen = njtMultipart(body, sizeof body, names, values, 2);
  req.errorBody = true;  // NJ Transit explains a refusal in the body, whatever the status
  if (!req.bodyLen) {
    *error = "login too long";
    return false;
  }
  bool ok = false;
  char token[sizeof token_] = "";
  const char* err = nullptr;
  int status = f.fetch(req, [&](ByteSource& src, int) {
    static char reply[512];
    if (!readBody(src, reply, sizeof reply)) {
      err = "bad reply";
      return false;
    }
    ok = parseNjtToken(reply, token, sizeof token, &err);
    return ok;
  });
  if (status < 0 && !err) err = "offline";
  else if (!ok && !err) err = "login HTTP error";
  if (ok) {
    fails_ = 0;
    nextTry_ = 0;
    failCode_ = 0;
    setToken(token);
  } else {
    failCode_ = failCode(err);
    lastFail_ = t;
    fails_++;
    if (refusal(failCode_)) {
      nextTry_ = -1;  // only when the person asks (new login, or Check login)
    } else if (failCode_ == 4) {
      nextTry_ = nextMidnight(t) + 600;
    } else {
      time_t wait = 600;
      for (int i = 0; i < fails_ && wait < 6 * 3600; i++) wait *= 2;
      nextTry_ = t + (wait > 6 * 3600 ? 6 * 3600 : wait);
    }
    *error = err;
  }
  saveHistory();
  return ok;
}

int NjtSession::call(const char* endpoint, const NjtField* fields, int n, const CredValues& creds, Fetcher& f,
                     const Fetcher::Body& onBody, const char** error) {
  if (!ensureToken(creds, f, error)) return 0;
  static char body[1200];
  const char* names[12];
  const char* values[12];
  int m = 0;
  names[m] = "token";
  values[m++] = token_;
  for (int i = 0; i < n && m < 12; i++, m++) {
    names[m] = fields[i].name;
    values[m] = fields[i].value ? fields[i].value : "";
  }
  HttpRequest req;
  snprintf(req.url, sizeof req.url, "%s%s", kBases[api_], endpoint);
  req.method = "POST";
  req.contentType = "multipart/form-data; boundary=" NJT_BOUNDARY;
  req.body = body;
  req.bodyLen = njtMultipart(body, sizeof body, names, values, m);
  if (!req.bodyLen) {
    *error = "request too long";
    return 0;
  }
  int status = 0;
  req.status = &status;
  req.errorBody = true;  // to tell an expired token from other errors
  static char reply[160];
  reply[0] = 0;
  int got = f.fetch(req, [&](ByteSource& src, int len) {
    if (status == 200) return onBody(src, len);
    readBody(src, reply, sizeof reply);
    return true;
  });
  if (got != 200) {
    // NJ Transit's "Invalid token." (HTTP 500): log in again next time.
    // Anything else (no connection, a busy server, a bad field) keeps it.
    if (invalidToken(reply) || got == 401 || got == 403) {
      dropToken();
      *error = "token expired";
    } else {
      *error = got < 0 ? "offline" : "HTTP error";
    }
  }
  return got;
}
