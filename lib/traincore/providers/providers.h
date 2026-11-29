#pragma once
// The provider objects, one per data source. registry.cpp lists them by city.
#include "../provider.h"

Provider& metroNorthProvider();
Provider& lirrProvider();
Provider& njTransitProvider();
Provider& mbtaRailProvider();
Provider& mbtaLocalProvider();  // MBTA bus & subway
Provider& tflProvider();        // London

// Read a (small) response body into buf, terminated; false if it didn't fit.
bool readBody(ByteSource& src, char* buf, size_t cap);
