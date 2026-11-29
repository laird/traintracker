#pragma once
// SHA-256 (FIPS 180-4), small and dependency-free, so firmware-update checks
// run the same in host tests as on the device.
#include <stddef.h>
#include <stdint.h>

class Sha256 {
 public:
  Sha256();
  void update(const uint8_t* data, size_t len);
  void finish(uint8_t out[32]);

 private:
  void block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t bufLen_ = 0;
  uint64_t total_ = 0;
};

// "e3b0c442..." -> bytes; false if not 64 hex digits.
bool parseHex32(const char* hex, uint8_t out[32]);
