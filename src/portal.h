#pragma once
#include "settings.h"

// Settings web page. Two modes:
//  * setup:  the device runs its own Wi-Fi network (apSsid/apPassword) with a
//            captive portal, so phones pop the page open after joining.
//  * home:   the same page on the home network, at http://<MDNS_NAME>.local/
// Saving writes the settings to flash; the caller then restarts.
void portalBegin(Settings& settings, bool setupMode, const char* apSsid, const char* apPassword);
// This tracker's zeroconf name ("traintracker-a2b"), for http://<name>.local/
void portalSetHostName(const char* name);
void portalLoop();
void portalEnd();
bool portalSaved();        // the user pressed Save
int portalSetupClients();  // devices joined to the setup network
