// ESP32-S3 stations (env:node) are normally set up over USB instead, with
// tools/station_setup. To build the settings in, copy this to
// include/node_config.h (git-ignored) and fill it in.
// With NODE_WIFI_SSID left empty the node only logs to its SD card.
#pragma once

// Network the node joins briefly to upload what it heard.
#define NODE_WIFI_SSID ""
#define NODE_WIFI_PASSWORD ""

// Collector endpoint and this node's token (see server/README.md).
#define NODE_INGEST_URL "https://copcity.net/api/ingest"
#define NODE_TOKEN ""

// Seconds between uploads. WiFi capture pauses for a few seconds each time
// (on the ESP32-S3, Bluetooth does too), so shorter is more live but hears a bit less.
#define NODE_UPLOAD_INTERVAL_S 60
