// Cities and providers. To add a city: add it to kCities, write a Provider
// (see tfl.cpp for an online one, rail.cpp for timetable ones) and list it in
// kProviders. Nothing else in the firmware or setup page needs to change.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "providers.h"

namespace {
const City kCities[] = {
    // Fonts: free look-alikes of the systems' own (Helvetica, Johnston); see fonts/README.md.
    {"nyc", "New York", "EST5EDT,M3.2.0,M11.1.0", false, "fnt-us"},
    {"bos", "Boston", "EST5EDT,M3.2.0,M11.1.0", false, "fnt-us"},
    {"lon", "London", "GMT0BST,M3.5.0/1,M10.5.0", true, "fnt-uk"},
};
const int kNumCities = sizeof kCities / sizeof kCities[0];

Provider* const* providers() {
  static Provider* const list[] = {
      &metroNorthProvider(), &lirrProvider(),      &njTransitProvider(),  // New York
      &mbtaRailProvider(),   &mbtaLocalProvider(),                        // Boston
      &tflProvider(),                                                      // London
  };
  return list;
}
const int kNumProviders = 6;
}  // namespace

int numCities() { return kNumCities; }
const City& cityAt(int i) { return kCities[i]; }
const City* cityByKey(const char* key) {
  for (const City& c : kCities)
    if (!strcmp(c.key, key)) return &c;
  return nullptr;
}

int numProviders() { return kNumProviders; }
Provider& providerAt(int i) { return *providers()[i]; }
Provider* providerByKey(const char* key) {
  for (int i = 0; i < kNumProviders; i++)
    if (!strcmp(providers()[i]->key(), key)) return providers()[i];
  return nullptr;
}
const City& cityOf(const Provider& p) {
  const City* c = cityByKey(p.cityKey());
  return c ? *c : kCities[0];
}

namespace {
time_t (*gClock)() = nullptr;
}
time_t providerNow() { return gClock ? gClock() : time(nullptr); }
void setProviderClock(time_t (*clock)()) { gClock = clock; }

namespace {
ProviderStore* gStore = nullptr;
}
void setProviderStore(ProviderStore* store) { gStore = store; }
ProviderStore* providerStore() { return gStore; }

void urlEncode(const char* s, char* out, size_t cap) {
  static const char kHex[] = "0123456789ABCDEF";
  size_t n = 0;
  for (; *s && n + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("-_.~", c)) {
      out[n++] = (char)c;
    } else {
      out[n++] = '%';
      out[n++] = kHex[c >> 4];
      out[n++] = kHex[c & 15];
    }
  }
  out[n] = 0;
}
