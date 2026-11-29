#pragma once
// Firmware updates on the device: daily check of the latest release, install
// at night (or on request), and the rollback rules that keep a bad update from
// bricking the tracker. The download/verify logic is lib/traincore/ota.cpp.
#include <stddef.h>

// At boot: notes whether this is a freshly installed firmware on probation.
void otaBegin();

// The tracker just reached the internet and got real data: a new firmware has
// proven itself, so make it permanent.
void otaConfirm();

// Call from loop() while running on Wi-Fi. Checks for updates (daily),
// installs when due, and rolls back a new firmware that never proved itself.
// `setupInUse`: someone is on the setup page right now (don't reboot under them).
void otaLoop(bool online, bool setupInUse);

// Setup page: install the available update as soon as possible.
void otaRequestInstall();

// For the setup page.
const char* otaVersion();    // running firmware, e.g. "v1.3.0" or "dev"
const char* otaAvailable();  // newer release seen, "" if none (or not checked)
const char* otaStatus();     // human-readable last result, "" if none
