#include "settings.h"

#include <Arduino.h>
#ifdef NODE_USB_SETUP
#include <Preferences.h>
#endif
#include <string.h>

#if __has_include("node_config.h")
#include "node_config.h"
#else
#include "node_config.example.h"
#endif

namespace settings {
namespace {

struct Data {
  uint8_t count;
  Network networks[kMaxNetworks];
  char token[65];
};

Data g_data = {};

}  // namespace

void begin() {
#ifdef NODE_USB_SETUP
  Preferences prefs;
  if (prefs.begin("station", true)) {
    const bool ok = prefs.getBytesLength("data") == sizeof(Data) &&
                    prefs.getBytes("data", &g_data, sizeof(Data)) == sizeof(Data) && g_data.count <= kMaxNetworks;
    prefs.end();
    if (ok) return;
  }
#endif
  clear();
  if (NODE_WIFI_SSID[0]) addNetwork(NODE_WIFI_SSID, NODE_WIFI_PASSWORD);
  setToken(NODE_TOKEN);
}

bool configured() { return g_data.count > 0 && g_data.token[0] != '\0'; }
int networkCount() { return g_data.count; }
const Network& network(int i) { return g_data.networks[i]; }
const char* token() { return g_data.token; }

void clear() { memset(&g_data, 0, sizeof(g_data)); }

bool addNetwork(const char* ssid, const char* password) {
  if (g_data.count >= kMaxNetworks || !ssid[0]) return false;
  Network& n = g_data.networks[g_data.count];
  if (strlen(ssid) >= sizeof(n.ssid) || strlen(password) >= sizeof(n.password)) return false;
  strcpy(n.ssid, ssid);
  strcpy(n.password, password);
  g_data.count++;
  return true;
}

bool setToken(const char* token) {
  if (strlen(token) >= sizeof(g_data.token)) return false;
  strcpy(g_data.token, token);
  return true;
}

bool save() {
#ifdef NODE_USB_SETUP
  Preferences prefs;
  if (!prefs.begin("station", false)) return false;
  const bool ok = prefs.putBytes("data", &g_data, sizeof(Data)) == sizeof(Data);
  prefs.end();
  return ok;
#else
  return false;
#endif
}

}  // namespace settings
