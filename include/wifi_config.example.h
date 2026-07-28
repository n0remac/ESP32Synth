#pragma once

// Copy this file to include/wifi_config.h and add as many networks as needed.
// The ESP32 tries each entry in order. wifi_config.h is ignored by Git so
// passwords are not accidentally committed.

#define SYNTH_WIFI_HOSTNAME "synthsuit"

#define SYNTH_WIFI_NETWORKS \
    { "First WiFi name", "first-password" }, \
    { "Second WiFi name", "second-password" }

