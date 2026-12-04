#pragma once
// Data sources ("providers") and the cities they serve.
//
// Adding a city or a transit system = one Provider subclass in providers/ plus
// one line in providers/registry.cpp. See docs/ADDING_A_CITY.md.
//
// Two kinds of provider:
//  * timetable providers (Metro-North, LIRR, NJ Transit, MBTA Commuter Rail)
//    ship their stations and schedule in flash (data/*.h, from
//    tools/gen_schedule.py) and add live data on top;
//  * search providers (London TfL, MBTA bus & subway) find stops through an
//    online API from the setup page and show live departures only -- for
//    networks far too big to store (thousands of bus stops).
#include <stddef.h>
#include <stdint.h>

#include <functional>

#include "departure.h"
#include "gtfs_rt.h"  // ByteSource
#include "netdata.h"

struct Cancellation;  // cancellations.h
struct ServiceNote;   // service_notes.h

struct City {
  const char* key;   // "nyc"
  const char* name;  // "New York"
  const char* tz;    // POSIX TZ, e.g. "EST5EDT,M3.2.0,M11.1.0"
  bool clock24;      // show 16:05 rather than 4:05
  const char* fontKey;  // font pack drawn with (tools/gen_fonts.py), e.g. "fnt-us"; nullptr = built-in fonts
};

// One HTTP request, built by a provider and run by a Fetcher.
struct HttpRequest {
  char url[640] = "";
  const char* method = "GET";
  const char* contentType = nullptr;  // for POST
  const char* body = nullptr;
  size_t bodyLen = 0;
  const char* headerName = nullptr;  // one optional extra header
  const char* headerValue = nullptr;
  bool errorBody = false;  // also hand over the body of a non-200 reply (it explains the error)
  int* status = nullptr;   // if set, the fetcher stores the HTTP status here before handing over the body
};

// Runs HTTP requests: real HTTPS on the device, recorded responses in tests.
class Fetcher {
 public:
  using Body = std::function<bool(ByteSource& body, int length)>;
  virtual ~Fetcher() {}
  // Returns the HTTP status (onBody is called only for 200), or < 0 on a
  // network error.
  virtual int fetch(const HttpRequest& req, const Body& onBody) = 0;
};

// A login/key field the user can fill in on the setup page. Shown only when
// its provider is selected.
struct CredField {
  const char* key;    // form field and settings (NVS) key, <= 15 characters, unique
  const char* label;  // "NJ Transit API user name"
  bool secret;        // password-style: never sent back to the page
  bool required;      // live data needs it
};

// Credential values for one provider, in its credFields() order.
struct CredValues {
  const char* v[4] = {"", "", "", ""};
  const char* operator[](int i) const { return i >= 0 && i < 4 && v[i] ? v[i] : ""; }
};

// A stop the user can pick on the setup page (search providers).
struct StopChoice {
  char stop[40] = "";       // stop id
  char name[48] = "";       // what to call it on the screen
  char route[24] = "";      // line filter, "" = any
  char label[72] = "";      // how the page lists it: "Victoria · Northbound - Platform 6"
  char dir[32] = "";        // direction filter (provider-specific), "" = any
  bool needsOptions = false;  // a group (station, bus stop pair): ask options() for concrete choices
};

struct LiveResult {
  bool ok = false;
  const char* error = nullptr;
  uint64_t feedTime = 0;  // source's own clock, if it has one (unix seconds)
  int seen = 0;           // items in the response, for logging
  int httpStatus = 0;     // of the data request (-1 = no connection), where a provider needs it
};

class Provider {
 public:
  virtual ~Provider() {}
  virtual const char* key() const = 0;      // stored in settings: "mnr", "tfl"
  virtual const char* name() const = 0;     // "Metro-North"
  virtual const char* cityKey() const = 0;  // "nyc"
  // What the platform number is called on screen ("Trk 4", "Plat 6").
  virtual const char* trackWord() const { return "Trk"; }

  // Timetable providers: stations, lines and schedule (compiled in or
  // downloaded). needsTimetable() is true for them even while timetable() is
  // still null (not downloaded yet).
  virtual bool needsTimetable() const { return false; }
  virtual const NetData* timetable() const { return nullptr; }

  // Search providers: placeholder text for the search box; nullptr if not searchable.
  virtual const char* searchHint() const { return nullptr; }
  virtual int search(const char* text, const CredValues& creds, Fetcher& f, StopChoice* out, int cap,
                     const char** error) {
    return 0;
  }
  // Concrete choices (platforms, sides of the road) inside a group from search().
  virtual int options(const StopChoice& group, const CredValues& creds, Fetcher& f, StopChoice* out, int cap,
                      const char** error) {
    return 0;
  }

  // Login/key fields this provider uses (may be none).
  virtual int credFields(const CredField** out) const {
    *out = nullptr;
    return 0;
  }
  // Can we get live data with these credentials?
  virtual bool hasLive(const CredValues& creds) const { return true; }
  // Fetch live departures for q at or after notBefore into out (sorted, <= cap).
  virtual LiveResult live(const Query& q, const CredValues& creds, Fetcher& f, int64_t notBefore, Departure* out,
                          int* n, int cap) = 0;
  // Drop what's held in memory (a login token), as a restart would. Tests use it.
  virtual void forget() {}
  // The setup page's "Check login" button: does the login work? Systems with
  // a login override both. Returns true if it does; *msg says what happened,
  // in words for the person setting up (e.g. why NJ Transit refused).
  virtual bool canCheckLogin() const { return false; }
  // Systems whose login people must apply for: where to sign up, and the
  // steps (one per line), shown on the setup page beside the login fields.
  virtual const char* signupUrl() const { return nullptr; }
  virtual const char* signupSteps() const { return nullptr; }
  // The saved login's state, without going online (no login is spent):
  // > 0 working, < 0 a problem the person must fix, 0 nothing to say.
  virtual int loginStatus(const CredValues& creds, char* msg, size_t cap) {
    (void)creds;
    if (cap) msg[0] = 0;
    return 0;
  }
  // Help beside the login: one item per line, "text|https://link" or plain "text".
  virtual const char* loginHelp() const { return nullptr; }
  // Trains the railroad has cancelled, from its service alerts (fetched with
  // the live data). The screen drops them, including ones only the timetable knows.
  virtual int cancellations(const Cancellation** out) const {
    *out = nullptr;
    return 0;
  }
  // Line-wide news for the rider's station and line (delays, suspensions,
  // buses replacing trains), most important first, fetched with the live
  // data. The screen shows the first one, alternating with the board.
  virtual int serviceNotes(const ServiceNote** out) const {
    *out = nullptr;
    return 0;
  }
  virtual bool checkLogin(const CredValues& creds, Fetcher& f, char* msg, size_t cap) {
    (void)creds, (void)f;
    if (cap) msg[0] = 0;
    return false;
  }
};

// Small values a provider keeps across restarts, such as an API token and a
// count of recent logins. The device keeps them in flash (NVS); keys are at
// most 15 characters. Without a store (nullptr) nothing is kept.
class ProviderStore {
 public:
  virtual ~ProviderStore() {}
  virtual bool get(const char* key, char* out, size_t cap) = 0;  // false if absent
  virtual void put(const char* key, const char* value) = 0;
};
void setProviderStore(ProviderStore* store);
ProviderStore* providerStore();

int numCities();
const City& cityAt(int i);
const City* cityByKey(const char* key);

int numProviders();
Provider& providerAt(int i);
Provider* providerByKey(const char* key);
const City& cityOf(const Provider& p);

// The time providers use for rate limits (time(nullptr) unless a test sets a clock).
time_t providerNow();
void setProviderClock(time_t (*clock)());

// Percent-encode s for a URL path or query value.
void urlEncode(const char* s, char* out, size_t cap);
