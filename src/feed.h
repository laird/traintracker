#pragma once
// Live data on the device: runs the selected provider over HTTPS.
#include "departure.h"
#include "provider.h"
#include "settings.h"

// HTTPS requests for providers (WiFiClientSecure + Mozilla root CAs).
class DeviceFetcher : public Fetcher {
 public:
  int fetch(const HttpRequest& req, const Body& onBody) override;
};
DeviceFetcher& deviceFetcher();

// Live departures for the configured stop.
struct LiveData {
  static const int kCap = 12;
  Departure trains[kCap];
  int count = 0;
  time_t fetchedAt = 0;  // wall-clock time of the last good fetch (0 = never)
  char error[40] = "";   // last failure, "" if the last fetch worked
};

// Fetch (blocking, ~1-3 s). On success replaces live.trains. If the clock is
// not set yet and the source has a timestamp, sets the clock and returns
// false so the caller can fetch again with the right cutoff.
bool fetchLive(const Settings& s, LiveData& live);

// How live data is doing, for the info screen and the setup page.
struct LiveHealth {
  time_t updated = 0;      // last good fetch (wall clock), 0 = never
  time_t failingSince = 0; // first failure of the current run of failures, 0 = working
  char error[40] = "";     // the last failure, as the provider put it
};
const LiveHealth& liveHealth();
// A failure in a few plain words: "no connection", "login refused", "server trouble" ...
const char* liveErrorWords(const char* error);
