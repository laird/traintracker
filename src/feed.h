#pragma once
#include "departure.h"
#include "network.h"

// Live departures for the configured station.
struct LiveData {
  static const int kCap = 12;
  Departure trains[kCap];
  int count = 0;
  time_t fetchedAt = 0;  // wall-clock time of the last good fetch (0 = never)
  char error[40] = "";   // last failure, "" if the last fetch worked
};

// NJ Transit's live data needs the user's RailData API login (set at boot).
void setNjtLogin(const char* user, const char* password);

// Does this railroad have live data we can fetch (with the login we have)?
bool hasLiveData(const NetData& net);

// Download and decode live data (blocking, ~1-3 s). On success replaces
// live.trains. If the clock is not set yet and the source has a timestamp,
// sets the clock and returns false so the caller can fetch again.
bool fetchLive(const Resolved& q, LiveData& live);
