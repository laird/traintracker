#pragma once
// NJ Transit's developer APIs (https://developer.njtransit.com): every
// read-only call of the four APIs an account can subscribe to. Each API has
// its own login call and its own token:
//
//   RailData   https://raildata.njtransit.com/api/TrainData/  login: getToken
//   Rail GTFS  https://raildata.njtransit.com/api/GTFSRT/     login: getToken
//   Bus data   https://pcsdata.njtransit.com/api/BUSDV2/      login: authenticateUser
//   Bus GTFS   https://pcsdata.njtransit.com/api/GTFS/        login: authenticateUser
//
// All calls are POST multipart/form-data: the login takes username +
// password (the developer user ID, not the email), data calls take `token`
// plus their own fields. From NJ Transit's documentation:
//   * tokens last 24 hours (RailData; the others say "hours");
//   * the login and isValidToken calls together are limited to 10 a day per
//     account, reset at midnight; GTFS-realtime calls are unlimited, other
//     data calls 40,000 a day (getStationSchedule: 5 a day);
//   * an invalid or expired token: HTTP 500 {"errorMessage":"Invalid token."}.
//
// NjtSession handles the token: it logs in only when needed, keeps the token
// across restarts (ProviderStore), and stays well inside the login limit.
// The bus API's operator console (BUSConsole: dispatching, cancelling trips)
// is deliberately not here.
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "provider.h"

enum NjtApi { kNjtRailData, kNjtRailGtfs, kNjtBusData, kNjtBusGtfs, kNumNjtApis };

struct NjtEndpoint {
  NjtApi api;
  const char* name;    // "getTrainSchedule19Rec"
  const char* fields;  // its form fields besides the token, comma-separated ("station,line"); "" = none
  bool binary;         // protobuf or zip rather than JSON
  const char* about;
};

const char* njtApiName(NjtApi api);  // "RailData", "Rail GTFS", "Bus data", "Bus GTFS"
const char* njtApiKey(NjtApi api);   // for commands and settings: "rail", "railgtfs", "bus", "busgtfs"
const char* njtApiBase(NjtApi api);  // "https://raildata.njtransit.com/api/TrainData/"
const char* njtLoginCall(NjtApi api);  // "getToken" or "authenticateUser"
int njtNumEndpoints();
const NjtEndpoint& njtEndpointAt(int i);
const NjtEndpoint* njtEndpoint(NjtApi api, const char* name);
bool njtApiByKey(const char* key, NjtApi* out);

struct NjtField {
  const char* name;
  const char* value;
};

class NjtSession {
 public:
  explicit NjtSession(NjtApi api);

  // Call one of the API's endpoints, logging in first if there is no token
  // (and a login is allowed now). A 200 reply's body goes to onBody. Returns
  // the HTTP status, or 0 if there was no token to call with; *error says why
  // something failed ("token expired", "login refused", "login wait", ...).
  int call(const char* endpoint, const NjtField* fields, int n, const CredValues& creds, Fetcher& f,
           const Fetcher::Body& onBody, const char** error);

  // Make sure there is a token. `now`: the person pressed "Check login", so
  // don't wait out an earlier failure (the daily limits still apply).
  bool ensureToken(const CredValues& creds, Fetcher& f, const char** error, bool now = false);
  bool hasToken() const { return token_[0] != 0; }
  // Is a token stored for this login (after a restart too)? Never logs in.
  bool storedToken(const CredValues& creds) {
    if (!token_[0]) restore();
    checkAccount(creds);
    return token_[0] != 0;
  }
  void dropToken() { setToken(""); }
  void forget();  // as after a restart: what's in memory is gone, what's stored stays

  // When the next login may happen by itself: 0 = now, -1 = only when the
  // person asks (NJ Transit refused the login).
  time_t nextLogin() const { return nextTry_; }
  // The last login's failure ("login refused", "daily limit", ...), nullptr if
  // it worked or none was tried; and when (unix time).
  const char* lastError() const;
  time_t lastFailure() const { return lastFail_; }

  // The tracker's own cap, under NJ Transit's 10 a day: the rest are left
  // for the account holder (the Swagger page, curl, ...).
  static const int kMaxLoginsPerDay = 6;

 private:
  bool login(const CredValues& c, Fetcher& f, const char** error, bool now);
  void checkAccount(const CredValues& c);
  void restore();
  void saveHistory();
  void setToken(const char* t);
  void key(char* out, size_t cap, const char* what) const;

  NjtApi api_;
  char token_[160] = "";
  bool restored_ = false;
  time_t logins_[kMaxLoginsPerDay] = {};
  int numLogins_ = 0;
  int fails_ = 0;        // failed logins in a row
  time_t nextTry_ = 0;   // no login before this (-1: only when asked)
  time_t lastFail_ = 0;
  int failCode_ = 0;     // why the last login failed (see njt_api.cpp)
  uint32_t account_ = 0;  // hash of the login in use
};

// Plain-words explanation of a login error, for the setup page.
const char* njtLoginMessage(const char* error);
