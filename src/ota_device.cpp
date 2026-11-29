// Why an update can't brick the tracker:
//
//  1. Two app slots (partitions.csv). The update is written to the slot that
//     is NOT running; the running firmware is never touched.
//  2. The image is checked before it may boot: exact size and SHA-256 from the
//     release manifest (fetched over verified HTTPS), then ESP-IDF's own image
//     check (header, chip type, checksum) in Update.end().
//  3. Switching is one atomic write of the "otadata" partition (two copies
//     with sequence numbers and CRCs). Power loss before it: old firmware boots.
//     Power loss after it: new firmware boots. Nothing in between.
//  4. Probation: the new firmware boots as "pending verify". Only after it has
//     reached the internet and fetched real departures does it mark itself
//     valid. If it crashes, hangs (watchdog), or resets for any reason before
//     that, the bootloader goes back to the old firmware. If it runs but never
//     gets online within OTA_PROVE_WITHIN_S, it rolls itself back.
//  5. A version that failed is remembered and not retried.
//
// The bootloader, partition table and Wi-Fi settings are never rewritten by
// an update, and USB flashing (ROM bootloader) always works as a last resort.
#include "ota_device.h"

#include <Arduino.h>
#include <Preferences.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <time.h>

#include "config.h"
#include "display.h"
#include "feed.h"
#include "ota.h"

// Arduino marks every new firmware valid at startup unless told otherwise;
// returning true leaves that to otaConfirm() (rule 4 above).
bool verifyRollbackLater() { return true; }

namespace {
bool gProbation = false;  // running a new firmware that hasn't proven itself
bool gRequested = false;
bool gChecked = false;
uint32_t gLastCheck = 0;
OtaManifest gAvail;
char gStatus[48] = "";

// Writes into the inactive app slot via Arduino's Update (ESP-IDF esp_ota_*).
// Update keeps the image's first bytes back until end(), so a half-written
// slot is never bootable.
class SlotSink : public OtaSink {
 public:
  bool begin(uint32_t size) override { return Update.begin(size, U_FLASH); }
  bool write(const uint8_t* d, size_t n) override {
    if (Update.write((uint8_t*)d, n) != n) return false;
    uint32_t pct = Update.progress() * 100 / Update.size();
    if (pct / 10 != shown_ / 10) {
      shown_ = pct;
      char line[16];
      snprintf(line, sizeof line, "%u%%", (unsigned)pct);
      displayMessage("Updating", line);
    }
    return true;
  }
  bool commit() override { return Update.end(false); }  // verifies, then atomic boot switch
  void abort() override { Update.abort(); }

 private:
  uint32_t shown_ = 0;
};

bool nightTime() {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;
  struct tm lt;
  localtime_r(&now, &lt);
  return lt.tm_hour >= OTA_INSTALL_FROM && lt.tm_hour < OTA_INSTALL_TO;
}

// Fetch the release manifest; fills gAvail if it offers something newer for this board.
void check() {
  static char buf[2048];
  size_t len = 0;
  HttpRequest req;
  snprintf(req.url, sizeof req.url, "%s", OTA_MANIFEST_URL);
  int code = deviceFetcher().fetch(req, [&](ByteSource& b, int) {
    int c;
    while ((c = b.read()) >= 0 && len < sizeof buf - 1) buf[len++] = (char)c;
    return true;
  });
  buf[len] = 0;
  if (code != 200) {
    snprintf(gStatus, sizeof gStatus, "update check failed (%d)", code);
    return;
  }
  otaConfirm();  // reached GitHub over verified HTTPS: the network works
  OtaManifest m;
  const char* err = "";
  if (!parseOtaManifest(buf, FW_BOARD, &m, &err)) {
    snprintf(gStatus, sizeof gStatus, "%s", err);
    return;
  }
  Preferences p;
  p.begin("ota", true);
  String bad = p.getString("bad", "");
  p.end();
  if (compareVersions(m.version, FW_VERSION) <= 0) {
    gAvail = OtaManifest();
    snprintf(gStatus, sizeof gStatus, "up to date");
  } else if (bad == m.version) {
    gAvail = OtaManifest();
    snprintf(gStatus, sizeof gStatus, "%s failed before; skipped", m.version);
  } else {
    gAvail = m;
    snprintf(gStatus, sizeof gStatus, "%s available", m.version);
  }
  Serial.printf("ota: running %s, latest %s: %s\n", FW_VERSION, m.version, gStatus);
}

void install() {
  gRequested = false;
  Serial.printf("ota: installing %s (%u bytes)\n", gAvail.version, (unsigned)gAvail.size);
  displayMessage("Updating", gAvail.version);
  SlotSink sink;
  OtaResult r = downloadAndInstall(gAvail, deviceFetcher(), sink);
  if (!r.installed) {
    snprintf(gStatus, sizeof gStatus, "update failed: %s", r.error);
    gAvail = OtaManifest();  // try again after tomorrow's check
    Serial.printf("ota: %s\n", gStatus);
    return;  // still running the old firmware; nothing changed
  }
  Preferences p;
  p.begin("ota", false);
  p.putString("try", gAvail.version);  // so a rollback can tell which version failed
  p.end();
  displayMessage("Updated", "Restarting...");
  delay(1000);
  ESP.restart();
}
}  // namespace

void otaBegin() {
  esp_ota_img_states_t state;
  const esp_partition_t* running = esp_ota_get_running_partition();
  gProbation = esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  Preferences p;
  p.begin("ota", false);
  String tried = p.getString("try", "");
  if (tried.length() && tried != FW_VERSION) {
    // We installed `tried`, yet the old firmware is running: it was rolled back.
    p.putString("bad", tried);
    snprintf(gStatus, sizeof gStatus, "%s failed; kept %s", tried.c_str(), FW_VERSION);
  }
  if (tried.length()) p.remove("try");
  p.end();
  Serial.printf("ota: firmware %s for %s in %s%s\n", FW_VERSION, FW_BOARD, running ? running->label : "?",
                gProbation ? " (new: on probation)" : "");
}

void otaConfirm() {
  if (!gProbation) return;
  gProbation = false;
  esp_ota_mark_app_valid_cancel_rollback();
  snprintf(gStatus, sizeof gStatus, "updated to %s", FW_VERSION);
  Serial.println("ota: new firmware works; rollback cancelled");
}

void otaLoop(bool online, bool setupInUse) {
  if (gProbation && !setupInUse && millis() > OTA_PROVE_WITHIN_S * 1000UL) {
    Serial.println("ota: new firmware never got online; going back to the previous one");
    displayMessage("Update failed", "Going back...");
    delay(1000);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
  if (!online) return;
  // First check a few minutes after boot, then daily (or right away if asked).
  bool due = !gChecked ? millis() > 120000UL : millis() - gLastCheck > 86400000UL;
  if (due || (gRequested && !gAvail.size)) {
    gChecked = true;
    gLastCheck = millis();
    check();
    if (gRequested && !gAvail.size) gRequested = false;
  }
  if (gAvail.size && !gProbation && (gRequested || nightTime())) install();
}

void otaRequestInstall() { gRequested = true; }
const char* otaVersion() { return FW_VERSION; }
const char* otaAvailable() { return gAvail.version; }
const char* otaStatus() { return gStatus; }
