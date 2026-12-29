#include "usb_setup.h"

#ifdef NODE_USB_SETUP

#include <Arduino.h>
#include <string.h>

#include "sdlog.h"
#include "settings.h"
#include "uplink.h"

// Commands, one per line, each answered with one line starting with '@':
//   HELLO                      what this is and whether it is set up
//   CLEAR                      forget networks and code (in memory)
//   WIFI <ssid hex> <pw hex>   add a network ("-" for no password)
//   TOKEN <code>
//   SAVE                       keep the above across power-offs
//   TEST                       join WiFi, check in with the server, report
// Passwords and codes are never sent back.

namespace usb_setup {
namespace {

struct Port {
  Stream* io;
  char line[256];
  size_t len;
  bool overflow;
};

Port g_ports[] = {{&Serial, "", 0, false}, {&Serial0, "", 0, false}};
bool g_radio_ok = false;

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool unhex(const char* in, char* out, size_t cap) {
  const size_t n = strlen(in);
  if (n % 2 || n / 2 >= cap) return false;
  for (size_t i = 0; i < n / 2; i++) {
    const int hi = hexDigit(in[2 * i]), lo = hexDigit(in[2 * i + 1]);
    if (hi < 0 || lo < 0 || (hi == 0 && lo == 0)) return false;
    out[i] = (char)(hi << 4 | lo);
  }
  out[n / 2] = '\0';
  return true;
}

bool addWifi(char* args) {
  char* pw = strchr(args, ' ');
  if (!pw) return false;
  *pw++ = '\0';
  char ssid[33], password[65] = "";
  if (!unhex(args, ssid, sizeof(ssid))) return false;
  if (strcmp(pw, "-") != 0 && !unhex(pw, password, sizeof(password))) return false;
  return settings::addNetwork(ssid, password);
}

void handle(Stream& io, char* line) {
  char* args = strchr(line, ' ');
  if (args) *args++ = '\0';
  bool ok = false;
  if (!strcmp(line, "HELLO")) {
    io.printf("@HELLO drone-log radio=%s networks=%d code=%s sd=%s\n", g_radio_ok ? "ok" : "failed",
              settings::networkCount(), settings::token()[0] ? "yes" : "no", sdlog::ready() ? "yes" : "no");
    return;
  }
  if (!strcmp(line, "TEST")) {
    const uplink::CheckIn r = uplink::checkIn(millis());
    io.printf("@TEST wifi=%s http=%d\n", r.wifi, r.http);
    return;
  }
  if (!strcmp(line, "CLEAR")) {
    settings::clear();
    ok = true;
  } else if (!strcmp(line, "WIFI") && args) {
    ok = addWifi(args);
  } else if (!strcmp(line, "TOKEN") && args) {
    ok = settings::setToken(args);
  } else if (!strcmp(line, "SAVE")) {
    ok = settings::save();
  }
  io.println(ok ? "@OK" : "@ERROR");
}

}  // namespace

void begin(bool radio_ok) { g_radio_ok = radio_ok; }

void tick() {
  for (Port& p : g_ports) {
    while (p.io->available()) {
      const char c = (char)p.io->read();
      if (c == '\r') continue;
      if (c != '\n') {
        if (p.len < sizeof(p.line) - 1) p.line[p.len++] = c;
        else p.overflow = true;
        continue;
      }
      p.line[p.len] = '\0';
      if (p.overflow) p.io->println("@ERROR");
      else if (p.len) handle(*p.io, p.line);
      p.len = 0;
      p.overflow = false;
    }
  }
}

}  // namespace usb_setup

#else

namespace usb_setup {
void begin(bool) {}
void tick() {}
}  // namespace usb_setup

#endif
