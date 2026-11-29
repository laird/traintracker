#include "feed.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <string.h>
#include <sys/time.h>

#include "certs.h"
#include "config.h"
#include "gtfs_rt.h"
#include "mbta_v3.h"

namespace {
bool timeValid() { return time(nullptr) > 1700000000; }

enum class Source { None, MtaGtfsRt, MbtaV3 };

Source sourceFor(const NetData& net, const char** url) {
  if (!strcmp(net.key, "mnr")) {
    *url = MNR_FEED_URL;
    return Source::MtaGtfsRt;
  }
  if (!strcmp(net.key, "lirr")) {
    *url = LIRR_FEED_URL;
    return Source::MtaGtfsRt;
  }
  if (!strcmp(net.key, "mbta")) return Source::MbtaV3;
  return Source::None;
}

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

bool hasLiveData(const NetData& net) {
  const char* url = nullptr;
  return sourceFor(net, &url) != Source::None;
}

bool fetchLive(const Resolved& q, LiveData& live) {
  if (!q.ok()) {
    snprintf(live.error, sizeof live.error, "bad station");
    return false;
  }
  const char* url = nullptr;
  Source source = sourceFor(*q.net, &url);
  if (source == Source::None) {
    snprintf(live.error, sizeof live.error, "no live data");
    return false;
  }
  static char mbtaUrl[512];
  if (source == Source::MbtaV3) {
    if (!mbtaPredictionsUrl(q, mbtaUrl, sizeof mbtaUrl)) {
      snprintf(live.error, sizeof live.error, "bad URL");
      return false;
    }
    url = mbtaUrl;
  }

  WiFiClientSecure client;
  client.setCACert(kRootCAs);
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding: read the body as-is
  http.setTimeout(15000);
  http.setUserAgent("traintracker-esp32/3.0");
  if (source == Source::MbtaV3) {
    http.addHeader("Accept", "application/vnd.api+json");
#ifdef MBTA_API_KEY
    http.addHeader("x-api-key", MBTA_API_KEY);
#endif
  }
  if (!http.begin(client, url)) {
    snprintf(live.error, sizeof live.error, "bad URL");
    return false;
  }
  uint32_t t0 = millis();
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    snprintf(live.error, sizeof live.error, code < 0 ? "net %d" : "HTTP %d", code);
    Serial.printf("live: %s (%s)\n", live.error, http.errorToString(code).c_str());
    http.end();
    return false;
  }

  int len = http.getSize();
  StreamSource src(*http.getStreamPtr(), 10000);
  Departure fresh[LiveData::kCap];
  int n = 0;
  int64_t notBefore = timeValid() ? (int64_t)time(nullptr) - 60 : 0;
  bool ok;
  const char* err = nullptr;
  uint64_t feedTime = 0;
  if (source == Source::MtaGtfsRt) {
    GtfsRtResult r = parseGtfsRt(src, len > 0 ? (uint32_t)len : 0, q, notBefore, fresh, &n, LiveData::kCap);
    ok = r.ok;
    err = r.error;
    feedTime = r.feedTimestamp;
    Serial.printf("live: %s %d bytes in %lu ms, %d trips, %d match, %d upcoming\n", q.net->key, len,
                  (unsigned long)(millis() - t0), r.tripsSeen, r.matched, n);
  } else {
    MbtaResult r = parseMbtaPredictions(src, q, notBefore, fresh, &n, LiveData::kCap);
    ok = r.ok;
    err = r.error;
    Serial.printf("live: mbta %d bytes in %lu ms, %d predictions, %d upcoming\n", len,
                  (unsigned long)(millis() - t0), r.predictions, n);
  }
  http.end();
  if (!ok) {
    snprintf(live.error, sizeof live.error, "feed %s", err ? err : "?");
    Serial.printf("live: %s\n", live.error);
    return false;
  }

  // No NTP yet? The MTA feed's own timestamp is good to a few seconds.
  if (!timeValid() && feedTime) {
    struct timeval tv = {(time_t)feedTime, 0};
    settimeofday(&tv, nullptr);
    return false;
  }

  memcpy(live.trains, fresh, sizeof fresh);
  live.count = n;
  live.fetchedAt = time(nullptr);
  live.error[0] = 0;
  return true;
}
