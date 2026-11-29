#pragma once
// Railroad timetables downloaded into the "ttdata" flash partition: loaded at
// boot (they survive power-off), refreshed weekly from the published release.
#include "provider.h"

// Map what's stored and make it available (call at boot, before using stops).
int timetablesBegin();

// Does this city have anything to download: railroad timetables or its font pack?
bool cityHasTimetables(const char* cityKey);

// Are any of the city's timetables missing or about to run out (today: YYYYMMDD)?
bool timetablesRenewalDue(const char* cityKey, uint32_t today);

// Bring the city's timetables up to date now (blocking: seconds to a minute).
// Returns true if everything needed is current.
bool timetablesUpdate(const char* cityKey, Fetcher& f, char* status, size_t cap);
