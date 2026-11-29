#pragma once
#include "settings.h"

// Settings persisted in NVS (survive reflashing unless flash is erased).
void loadSettings(Settings& s);
void saveSettings(const Settings& s);
