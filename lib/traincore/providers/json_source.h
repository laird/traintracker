#pragma once
// Lets ArduinoJson read straight from a ByteSource (an HTTP body stream).
#include <ArduinoJson.h>
#include <string.h>

#include "../gtfs_rt.h"

struct JsonByteReader {
  ByteSource& src;
  int read() { return src.read(); }
  size_t readBytes(char* buf, size_t n) {
    size_t i = 0;
    for (; i < n; i++) {
      int c = src.read();
      if (c < 0) break;
      buf[i] = (char)c;
    }
    return i;
  }
};

inline void copyField(char* dst, size_t cap, const char* src) {
  if (!src) src = "";
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}
