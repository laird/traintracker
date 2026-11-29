#pragma once
// NJ Transit RailData API (https://raildata.njtransit.com/swagger), GTFS-RT part:
//   POST /api/GTFSRT/getToken        form: username, password -> {"Authenticated":"True","UserToken":"..."}
//   POST /api/GTFSRT/getTripUpdates  form: token               -> GTFS-realtime TripUpdates (protobuf)
// Both take multipart/form-data. Needs a (free) developer account; each user
// enters their own on the setup page.
#include <stddef.h>

#define NJT_HOST "https://raildata.njtransit.com"
#define NJT_TOKEN_PATH "/api/GTFSRT/getToken"
#define NJT_TRIPS_PATH "/api/GTFSRT/getTripUpdates"
#define NJT_BOUNDARY "----traintracker7f3a9c"

// multipart/form-data body with the given fields. Returns its length, or 0 if
// it doesn't fit in cap.
size_t njtMultipart(char* out, size_t cap, const char* const* names, const char* const* values, int n);

// The getToken reply. On success copies the token and returns true; on
// failure sets *error to a short reason.
bool parseNjtToken(const char* json, char* token, size_t cap, const char** error);
