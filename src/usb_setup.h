// Line-based setup over USB, used by tools/station_setup. Works on both USB-C
// ports of an ESP32-S3-DevKitC-1.
#pragma once

namespace usb_setup {

void begin(bool radio_ok);
void tick();  // call from the main loop

}  // namespace usb_setup
