// WiFi networks and station code for the fixed node. With NODE_USB_SETUP they
// are entered over USB (see tools/station_setup) and kept in the board's own
// flash. Otherwise, or until that is done, include/node_config.h is used.
#pragma once

#include <stdint.h>

namespace settings {

constexpr int kMaxNetworks = 4;

struct Network {
  char ssid[33];
  char password[65];
};

void begin();
bool configured();  // at least one network and a station code
int networkCount();
const Network& network(int i);
const char* token();

// Changes stay in memory until save().
void clear();
bool addNetwork(const char* ssid, const char* password);
bool setToken(const char* token);
bool save();

}  // namespace settings
