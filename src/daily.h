// Daily Bend Police drone flight summary for the 4" CYD.
//
// The GitHub workflow in .github/workflows/daily-snapshot.yml copies the full
// dataset once a day and publishes latest.json (what was added, changed or
// removed since the day before, and the busiest spots). This module downloads
// that file over WiFi, keeps each day's copy on SD as /daily/YYYY-MM-DD.json
// (an existing file is never overwritten), and parses it for the screen.
//
// The WiFi network comes from /wifi.txt on the SD card (a name line then a
// password line, repeated for up to 8 networks), or else from
// include/cyd4_config.h. It only downloads; nothing is uploaded. Remote ID
// listening (WiFi and Bluetooth) pauses while it joins the network and
// downloads.
#pragma once

#include <stdint.h>

#include "ui.h"

namespace daily {

// Loads the newest copy already on the SD card.
void begin();

bool configured();

// Downloads when the check interval has passed. Blocks for a few seconds
// while it does; returns true if a download was attempted.
bool tick(uint32_t now_ms);

// Downloads now. Returns true on success.
bool syncNow(uint32_t now_ms);

const ui::Daily& get();

// Short status for the footer, e.g. "saved 12-25" or "WiFi not set".
const char* status();

}  // namespace daily
