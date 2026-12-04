// The next train or bus from your stop, color-coded by how long you have
// until it leaves: red = run, green = leave now, blue = wait.
//
// First boot (or hold BOOT for 2 s): a WIFI QR code joins the tracker's own
// setup Wi-Fi; the phone then opens a page to pick your home Wi-Fi, city,
// stop and direction (SETUP QR code if it doesn't). Afterwards the same page
// is at http://traintracker-xxx.local/ on your home network.
//
// Data: each provider's live API every FETCH_INTERVAL_S seconds; railroads
// also use their downloaded timetable (src/timetables.cpp) as a fallback and
// beyond the live data's horizon. Firmware updates: src/ota_device.cpp.
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>

#include "config.h"
#include "cancellations.h"
#include "service_notes.h"
#include "display.h"
#include "fontpack.h"
#include "feed.h"
#include "network.h"
#include "ota_device.h"
#include "portal.h"
#include "settings.h"
#include "store.h"
#include "timetables.h"

namespace {

enum class Mode { Connecting, Running, Setup };

Settings gSettings;
Provider* gProvider = nullptr;  // the selected data source
Resolved gQuery;                // timetable providers: gSettings.query looked up in the tables
Mode gMode = Mode::Connecting;
LiveData gLive;
uint32_t gModeSince = 0;
uint32_t gLastFetchMs = 0;
bool gFetchedOnce = false;
uint32_t gScreenKey = 0;      // hash of what is on screen; redraw when it changes
uint32_t gInfoUntil = 0;      // showing the info screen until this millis()
char gApSsid[32], gApPassword[16];
char gHostName[32];  // zeroconf name: traintracker-a2b(.local)
uint32_t gWifiLostSince = 0;  // Running, but the home Wi-Fi has been gone since (0 = connected)
bool gRescueAp = false;       // ... long enough that the setup Wi-Fi is open alongside

bool timeValid() { return time(nullptr) > 1700000000; }

uint32_t hashMix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }

// ---------------------------------------------------------------- modes

void startConnecting() {
  portalEnd();
  gMode = Mode::Connecting;
  gModeSince = millis();
  gScreenKey = 0;
  WiFi.setHostname(gHostName);  // the name routers show (must precede WiFi.mode)
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(gSettings.ssid, gSettings.password);
  displayMessage("Connecting", gSettings.ssid);
  Serial.printf("wifi: joining %s\n", gSettings.ssid);
}

void startSetup() {
  portalEnd();
  WiFi.disconnect(true);
  gMode = Mode::Setup;
  gModeSince = millis();
  gScreenKey = 0;
  portalBegin(gSettings, true, gApSsid, gApPassword);
  Serial.printf("setup: join %s (password %s), then open http://192.168.4.1/\n", gApSsid, gApPassword);
}

void startRunning() {
  gMode = Mode::Running;
  gModeSince = millis();
  gScreenKey = 0;
  gFetchedOnce = false;
  portalBegin(gSettings, false, nullptr, nullptr);
  Serial.printf("wifi: %s, settings at http://%s.local/ or http://%s/\n", WiFi.localIP().toString().c_str(),
                gHostName, WiFi.localIP().toString().c_str());
}

// Home Wi-Fi gone for a minute while running: keep trying it, keep showing
// the timetable, and open the setup Wi-Fi alongside so a new network (or
// password) can be entered from a phone. Closed again once Wi-Fi is back.
void startRescueAp() {
  portalEnd();
  portalBegin(gSettings, true, gApSsid, gApPassword);  // AP + station: still reconnecting
  gRescueAp = true;
  gScreenKey = 0;
  Serial.printf("wifi: lost; setup Wi-Fi %s open alongside\n", gApSsid);
}

void stopRescueAp() {
  portalEnd();
  WiFi.mode(WIFI_STA);
  portalBegin(gSettings, false, nullptr, nullptr);
  gRescueAp = false;
  gScreenKey = 0;
  Serial.println("wifi: back; setup Wi-Fi closed");
}

// ---------------------------------------------------------------- screens

void drawSetupScreen() {
  bool joined = portalSetupClients() > 0;
  uint32_t key = hashMix(0x5E7u, joined);
  if (key == gScreenKey) return;
  gScreenKey = key;
  if (!joined) {
    // Step 1: scanning this joins the setup network (Android camera / iOS camera both understand it).
    char qr[96];
    wifiQrText(gApSsid, gApPassword, qr, sizeof qr);
    char net[48], pw[40];
    snprintf(net, sizeof net, "Wi-Fi: %s", gApSsid);
    snprintf(pw, sizeof pw, "Password: %s", gApPassword);
    const char* lines[] = {"Scan with your phone", "camera to join:", net, pw};
    displayQr(qr, "WIFI", lines, 4);
  } else {
    // Step 2: most phones open the page by themselves; this QR is the backup.
    const char* lines[] = {"If the page didn't", "open, scan this or go to", "http://192.168.4.1"};
    displayQr("http://192.168.4.1/", "SETUP", lines, 3);
  }
}

// Look up the saved stop. gProvider stays null while there is no usable stop:
// none picked yet, or a railroad whose timetable isn't available (yet).
void resolveStop() {
  gProvider = gSettings.hasStop() ? providerByKey(gSettings.query.agency) : nullptr;
  gQuery = Resolved();
  if (gProvider && gProvider->needsTimetable()) {
    if (!gProvider->timetable()) {
      gProvider = nullptr;  // its timetable isn't downloaded yet: wait for it
      return;
    }
    gQuery = resolve(gSettings.query);
    if (!gQuery.ok()) gProvider = nullptr;  // a station a newer timetable dropped: pick again
  }
}

const char* stopName() {
  if (gQuery.ok()) return gQuery.net->stations[gQuery.station].name;
  return gSettings.query.stopName[0] ? gSettings.query.stopName : "(no stop yet)";
}

void drawInfoScreen() {
  if (!gProvider) return;
  char line[48], ip[40];
  if (gQuery.ok()) {
    const NetData& net = *gQuery.net;
    snprintf(line, sizeof line, "%s, %s %s", gQuery.line >= 0 ? net.lines[gQuery.line].name : "any line",
             gQuery.inbound ? "to" : "from", net.hubName);
  } else {
    snprintf(line, sizeof line, "%s", gSettings.query.route[0] ? gSettings.query.route : "all routes");
  }
  if (WiFi.status() == WL_CONNECTED) snprintf(ip, sizeof ip, "%s", WiFi.localIP().toString().c_str());
  else snprintf(ip, sizeof ip, "No Wi-Fi");
  char host[40];
  snprintf(host, sizeof host, "%s.local", gHostName);
  // How live data is doing: "Metro-North live 9:14", or why it isn't.
  char live[48];
  const LiveHealth& h = liveHealth();
  char t[12];
  if (!gProvider->hasLive(credsFor(gSettings, *gProvider))) {
    snprintf(live, sizeof live, "%s: timetable", gProvider->name());
  } else if (h.failingSince) {
    snprintf(live, sizeof live, "No live data: %s", liveErrorWords(h.error));
  } else if (h.updated) {
    struct tm lt;
    localtime_r(&h.updated, &lt);
    strftime(t, sizeof t, "%H:%M", &lt);
    snprintf(live, sizeof live, "%s live %s", gProvider->name(), t);
  } else {
    snprintf(live, sizeof live, "%s", gProvider->name());
  }
  const char* lines[] = {stopName(), line, live, host, ip};
  displayInfo(lines, 5);
}

// No stop yet (picked on the settings page, which can search everything once
// the tracker is online) -- show the way there.
bool drawPickStopScreen() {
  if (gProvider || WiFi.status() != WL_CONNECTED) return false;
  char url[48];
  snprintf(url, sizeof url, "http://%s/", WiFi.localIP().toString().c_str());
  uint32_t key = hashMix(0x570Bu, (uint32_t)WiFi.localIP());
  if (key != gScreenKey) {
    char host[40];
    snprintf(host, sizeof host, "%s.local", gHostName);
    const char* lines[] = {"Choose your stop:", "scan, or open", host};
    displayQr(url, "SETUP", lines, 3);
    gScreenKey = key;
  }
  return true;
}

void drawRunningScreen() {
  time_t now = time(nullptr);
  bool wifiOk = WiFi.status() == WL_CONNECTED;

  if (!timeValid()) {
    uint32_t key = hashMix(0x71Eu, wifiOk);
    if (key != gScreenKey) {
      displayMessage("Getting time", wifiOk ? "Contacting time server" : "Waiting for Wi-Fi");
      gScreenKey = key;
    }
    return;
  }

  if (drawPickStopScreen()) return;

  // Live trains first; the timetable only fills in past the live feed's
  // horizon, so canceled trains (absent from the feed) are not resurrected.
  // A few more than shown, so cancelled ones (from the railroad's alerts) can
  // be dropped.
  Departure trains[8];
  int count = 0;
  time_t cutoff = now + gSettings.timing.tooLate * 60;
  bool liveFresh = gLive.count > 0 && now - gLive.fetchedAt <= LIVE_MAX_AGE_S;
  time_t schedFrom = cutoff;
  if (liveFresh) {
    for (int i = 0; i < gLive.count; i++)
      if (gLive.trains[i].dep >= cutoff) insertSorted(trains, &count, 8, gLive.trains[i]);
    time_t horizon = (time_t)gLive.trains[gLive.count - 1].dep + 60;
    if (horizon > schedFrom) schedFrom = horizon;
  }
  ScheduleInfo si;
  if (gQuery.ok()) si = addScheduled(gQuery, schedFrom, trains, &count, 8);

  // Drop cancelled trains -- marked so in the live data, or named in the
  // railroad's alerts -- and remember the first (if within 2 hours) to say so.
  static Departure cancelled;
  static char reason[48];
  bool haveCancelled = false;
  const Cancellation* list;
  int numCancelled = gProvider ? gProvider->cancellations(&list) : 0;
  int kept = 0;
  for (int i = 0; i < count; i++) {
    const Cancellation* c = numCancelled ? findCancellation(trains[i], list, numCancelled) : nullptr;
    if (c && c->until && c->until <= now) c = nullptr;
    if (!c && !trains[i].cancelled) {
      trains[kept++] = trains[i];
      continue;
    }
    if (!haveCancelled && trains[i].dep - now < 2 * 3600) {
      cancelled = trains[i];
      // Why: the alert's reason, or "skips this stop" (MBTA), or nothing.
      const char* why = c ? c->reason : !strcmp(trains[i].status, "Skips this stop") ? "skips this stop" : "";
      snprintf(reason, sizeof reason, "%s", why);
      haveCancelled = true;
    }
  }
  count = kept;
  if (count > 3) count = 3;

  BoardView v;
  v.trains = trains;
  v.count = count;
  v.live = count > 0 && trains[0].live;
  v.pastEnd = si.pastEnd;
  v.wifiOk = wifiOk;
  v.now = now;
  v.settings = &gSettings;
  v.stationName = stopName();
  v.hubName = gQuery.ok() ? gQuery.net->hubName : "";
  v.net = gQuery.ok() ? gQuery.net : nullptr;
  v.trackWord = gProvider ? gProvider->trackWord() : "Trk";
  v.emptyDetail = gQuery.ok() ? "None in the timetable" : gLive.error[0] ? gLive.error : "None due right now";
  if (haveCancelled) {
    v.cancelled = &cancelled;
    v.cancelReason = reason;
  }
  // News about the line (delays, suspensions, buses ...): the most important.
  const ServiceNote* notes;
  if (gProvider && gProvider->serviceNotes(&notes) > 0) v.note = &notes[0];

  uint32_t key = hashMix(0xB0A2u, (uint32_t)(now / 60));
  key = hashMix(key, count);
  for (int i = 0; i < count; i++) {
    key = hashMix(key, (uint32_t)trains[i].dep);
    key = hashMix(key, (uint32_t)trains[i].arr);
    key = hashMix(key, trains[i].term);
    key = hashMix(key, (uint32_t)(trains[i].delaySec / 60));
    key = hashMix(key, ((uint32_t)trains[i].track[0] << 8) | trains[i].track[1] | (trains[i].bus() << 16));
  }
  // Something to fix, with a QR code to fix it: the home Wi-Fi is gone (join
  // the setup Wi-Fi), or the system refused the login (open the settings).
  char qr[96] = "", qrTitle[24] = "", why[160] = "";
  if (gRescueAp) {
    if (portalSetupClients() > 0) {
      snprintf(qr, sizeof qr, "http://192.168.4.1/");
      snprintf(qrTitle, sizeof qrTitle, "SETUP");
    } else {
      wifiQrText(gApSsid, gApPassword, qr, sizeof qr);
      snprintf(qrTitle, sizeof qrTitle, "Wi-Fi lost");
    }
    snprintf(why, sizeof why, "Can't reach %s. Scan to join the tracker's Wi-Fi and pick a network.", gSettings.ssid);
  } else if (gProvider && wifiOk && gProvider->loginStatus(credsFor(gSettings, *gProvider), why, sizeof why) < 0) {
    snprintf(qr, sizeof qr, "http://%s/", WiFi.localIP().toString().c_str());
    snprintf(qrTitle, sizeof qrTitle, "Login failed");
  }

  // Alternate the board with what needs saying: an alert (late, cancelled,
  // line news) and/or the QR code to fix something.
  bool haveAlert = boardHasAlert(v);
  uint32_t cycle = kBoardShowMs + (haveAlert ? kAlertShowMs : 0) + (qr[0] ? kQrShowMs : 0);
  uint32_t phase = millis() % cycle;
  if (qr[0] && phase >= kBoardShowMs + (haveAlert ? kAlertShowMs : 0)) {
    uint32_t qkey = hashMix(0x9A1Eu, (uint32_t)qr[7] | (uint32_t)qrTitle[0] << 8 | (uint32_t)strlen(qr) << 16);
    if (qkey != gScreenKey) {
      char host[40];
      snprintf(host, sizeof host, "%s.local", gHostName);
      const char* lines[] = {why, gRescueAp ? gApSsid : host};
      displayQrAlert(qr, qrTitle, lines, 2);
      gScreenKey = qkey;
    }
    return;
  }
  v.alert = haveAlert && phase >= kBoardShowMs;
  key = hashMix(key, v.live | (v.pastEnd << 1) | (wifiOk << 2) | (v.alert << 3) | (gRescueAp << 4));
  if (haveCancelled) key = hashMix(key, (uint32_t)cancelled.dep);
  if (v.note)
    for (const char* p = v.note->text; *p; p++) key = hashMix(key, (uint8_t)*p);
  if (key != gScreenKey) {
    displayBoard(v);
    gScreenKey = key;
  }
}

// The city's own look-alike typeface, once downloaded (built-in fonts until then).
void useCityFonts() {
  const City* city = cityByKey(gSettings.city);
  displaySetFonts(city ? fontPackByKey(city->fontKey) : nullptr);
}

// Railroad timetables are used until they run out. Once a day, check whether
// any is missing or ends within TIMETABLE_RENEW_DAYS; only then download
// (hourly retries while that keeps failing).
void maybeUpdateTimetables() {
  static uint32_t lastCheck = 0;
  static bool checked = false, failing = false;
  if (WiFi.status() != WL_CONNECTED || !timeValid() || !cityHasTimetables(gSettings.city)) return;
  uint32_t wait = failing ? 3600000UL : 86400000UL;
  if (checked && millis() - lastCheck < wait) return;
  checked = true;
  lastCheck = millis();
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  uint32_t today = (lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday;
  if (!timetablesRenewalDue(gSettings.city, today)) {
    failing = false;
    return;
  }
  // Only show it when something is waiting on it; otherwise update quietly.
  if (!gProvider) displayMessage("Timetables", "Downloading...");
  char status[48];
  failing = !timetablesUpdate(gSettings.city, deviceFetcher(), status, sizeof status);
  resolveStop();  // the tables may have been replaced
  useCityFonts();
  gScreenKey = 0;
}

// ---------------------------------------------------------------- button

// Short press: show station / settings address for a few seconds.
// Hold SETUP_HOLD_MS: open setup.
void pollButton() {
#ifdef SETUP_BUTTON_PIN
  static uint32_t downSince = 0;
  static bool handled = false;
  bool down = digitalRead(SETUP_BUTTON_PIN) == LOW;
  if (down && !downSince) {
    downSince = millis();
    handled = false;
  } else if (down && !handled && millis() - downSince >= SETUP_HOLD_MS) {
    handled = true;
    if (gMode != Mode::Setup) startSetup();
  } else if (!down && downSince) {
    if (!handled && millis() - downSince > 30 && gMode == Mode::Running) {
      gInfoUntil = millis() + 6000;
      drawInfoScreen();
      gScreenKey = 0;
    }
    downSince = 0;
  }
#endif
}

}  // namespace

// ---------------------------------------------------------------- setup / loop

void setup() {
  Serial.begin(115200);
#ifdef SETUP_BUTTON_PIN
  pinMode(SETUP_BUTTON_PIN, INPUT_PULLUP);
#endif
  displayBegin();
  displayLogo("Train Tracker");
  uint32_t logoShown = millis();
  loadSettings(gSettings);
  setProviderStore(&nvsProviderStore());  // e.g. NJ Transit's token survives restarts
  otaBegin();         // new firmware? it stays on probation until it gets online
  timetablesBegin();  // downloaded timetables, kept in flash across power-off
  resolveStop();
  const City* city = cityByKey(gSettings.city);
  if (!city) city = &cityAt(0);
  configTzTime(city->tz, "pool.ntp.org", "time.nist.gov");  // EST/EDT, GMT/BST, ...
  displaySetClock24(city->clock24);
  useCityFonts();

  // Setup network: short name (so its QR code is the small 25x25 kind) and a
  // fresh random password each boot -- it only ever travels via the QR code.
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(gApSsid, sizeof gApSsid, SETUP_AP_PREFIX "-%03X", ((mac[4] << 8) | mac[5]) & 0xFFF);
  snprintf(gHostName, sizeof gHostName, MDNS_NAME "-%03x", ((mac[4] << 8) | mac[5]) & 0xFFF);
  portalSetHostName(gHostName);
  snprintf(gApPassword, sizeof gApPassword, "%08lx", (unsigned long)esp_random());

  while (millis() - logoShown < 1500) delay(10);  // let the logo be seen
  if (gSettings.hasWifi()) startConnecting();
  else startSetup();
}

void loop() {
  pollButton();
  portalLoop();
  displayTick();

  if (portalSaved()) {
    displayMessage("Saved!", "Restarting...");
    delay(1500);  // let the browser receive the response
    ESP.restart();
  }

  otaLoop(gMode == Mode::Running && WiFi.status() == WL_CONNECTED && timeValid(),
          gMode == Mode::Setup && portalSetupClients() > 0);

  switch (gMode) {
    case Mode::Setup:
      drawSetupScreen();
      // Opened because the saved Wi-Fi failed? Retry it every few minutes,
      // as long as nobody is using the setup page.
      if (gSettings.hasWifi() && portalSetupClients() == 0 && millis() - gModeSince > 180000UL) startConnecting();
      break;

    case Mode::Connecting:
      if (WiFi.status() == WL_CONNECTED) startRunning();
      else if (millis() - gModeSince > WIFI_CONNECT_TIMEOUT_S * 1000UL) startSetup();
      break;

    case Mode::Running:
      if (WiFi.status() != WL_CONNECTED) {
        if (!gWifiLostSince) gWifiLostSince = millis() | 1;
        if (!gRescueAp && millis() - gWifiLostSince > 60000UL) startRescueAp();
      } else {
        gWifiLostSince = 0;
        if (gRescueAp) stopRescueAp();
      }
      maybeUpdateTimetables();
      if (WiFi.status() == WL_CONNECTED && gProvider && gProvider->hasLive(credsFor(gSettings, *gProvider)) &&
          gSettings.hasStop() &&
          (!gFetchedOnce || millis() - gLastFetchMs >= FETCH_INTERVAL_S * 1000UL)) {
        gFetchedOnce = true;
        gLastFetchMs = millis();
        if (fetchLive(gSettings, gLive)) otaConfirm();  // real data on screen: this firmware works
        else if (gLive.error[0] == 0)
          gLastFetchMs = millis() - FETCH_INTERVAL_S * 1000UL;  // clock was just set: refetch now
      }
      if (gInfoUntil && (int32_t)(millis() - gInfoUntil) < 0) break;
      gInfoUntil = 0;
      drawRunningScreen();
      break;
  }
  delay(10);
}
