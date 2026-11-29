#pragma once
// Firmware updates from the latest GitHub release.
//
// Each release carries manifest.json:
//   {"version":"v1.3.0","boards":{"c3round":{"url":"https://.../traintracker-c3round-app.bin",
//    "size":1201968,"sha256":"<64 hex>"}, ...}}
// The device fetches it (via .../releases/latest/download/manifest.json),
// and if the version is newer than its own, streams the image into the
// *other* app slot, checking size and SHA-256 before the slot may be booted.
// What makes this brick-proof lives in src/ota_device.cpp (two slots, ESP-IDF
// atomic boot switch, rollback if the new firmware doesn't prove itself).
#include <stddef.h>
#include <stdint.h>

#include "provider.h"

struct OtaManifest {
  char version[24] = "";
  char url[256] = "";
  uint32_t size = 0;
  uint8_t sha256[32] = {};
};

// Pick this board's entry; false (and *error) if missing or malformed.
bool parseOtaManifest(const char* json, const char* board, OtaManifest* out, const char** error);

// Release versions "v1.2.3" (also "1.2.3", "v1.2"); < 0, 0, > 0 like strcmp.
// Anything that isn't a release version (e.g. "dev") sorts below every release.
int compareVersions(const char* a, const char* b);

// Where the image goes: on the device, the inactive app slot.
class OtaSink {
 public:
  virtual ~OtaSink() {}
  virtual bool begin(uint32_t size) = 0;
  virtual bool write(const uint8_t* data, size_t len) = 0;
  // All bytes written and verified: make it the next boot (device: atomic).
  virtual bool commit() = 0;
  // Something was wrong: discard; the running firmware stays the boot choice.
  virtual void abort() = 0;
};

struct OtaResult {
  bool installed = false;
  const char* error = nullptr;
};

// Download m.url into sink; commit only if the size and SHA-256 match.
OtaResult downloadAndInstall(const OtaManifest& m, Fetcher& f, OtaSink& sink);
