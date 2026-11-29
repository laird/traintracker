#include "feed.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <sys/time.h>

#include "certs.h"
#include "config.h"
#include "gtfs_rt.h"

namespace {
bool timeValid() { return time(nullptr) > 1700000000; }

// Buffered byte reader over the HTTP stream with an inactivity timeout.
class StreamSource : public ByteSource {
 public:
  StreamSource(WiFiClient& s, uint32_t timeoutMs) : s_(s), timeoutMs_(timeoutMs) {}
  int read() override {
    if (pos_ < len_) return buf_[pos_++];
    uint32_t start = millis();
    while (!s_.available()) {
      if (!s_.connected() || millis() - start > timeoutMs_) return -1;
      delay(2);
    }
    int got = s_.read(buf_, sizeof buf_);
    if (got <= 0) return -1;
    len_ = got;
    pos_ = 1;
    return buf_[0];
  }

 private:
  WiFiClient& s_;
  uint32_t timeoutMs_;
  uint8_t buf_[512];
  int len_ = 0, pos_ = 0;
};
}  // namespace

bool fetchLive(const Query& q, LiveData& live) {
  WiFiClientSecure client;
  client.setCACert(kMtaRootCAs);
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding: the body is the raw protobuf
  http.setTimeout(15000);
  http.setUserAgent("traintracker-esp32/2.0");
  if (!http.begin(client, FEED_URL)) {
    snprintf(live.error, sizeof live.error, "bad URL");
    return false;
  }
  uint32_t t0 = millis();
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    snprintf(live.error, sizeof live.error, code < 0 ? "net %d" : "HTTP %d", code);
    Serial.printf("feed: %s (%s)\n", live.error, http.errorToString(code).c_str());
    http.end();
    return false;
  }

  int len = http.getSize();
  StreamSource src(*http.getStreamPtr(), 10000);
  Departure fresh[LiveData::kCap];
  int n = 0;
  int64_t notBefore = timeValid() ? (int64_t)time(nullptr) - 60 : 0;
  GtfsRtResult r = parseGtfsRt(src, len > 0 ? (uint32_t)len : 0, q, notBefore, fresh, &n, LiveData::kCap);
  http.end();

  Serial.printf("feed: %d bytes in %lu ms, %d trips, %d match, %d upcoming%s%s\n", len,
                (unsigned long)(millis() - t0), r.tripsSeen, r.matched, n, r.ok ? "" : ", error: ",
                r.ok ? "" : r.error);
  if (!r.ok) {
    snprintf(live.error, sizeof live.error, "feed %s", r.error ? r.error : "?");
    return false;
  }

  // No NTP yet? The feed's own timestamp is good to a few seconds.
  if (!timeValid() && r.feedTimestamp) {
    struct timeval tv = {(time_t)r.feedTimestamp, 0};
    settimeofday(&tv, nullptr);
    return false;
  }

  memcpy(live.trains, fresh, sizeof fresh);
  live.count = n;
  live.fetchedAt = time(nullptr);
  live.error[0] = 0;
  return true;
}
