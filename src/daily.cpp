#include "daily.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <NetworkClientSecure.h>
#include <SD.h>
#include <WiFi.h>
#include <string.h>

#include "rid_rx.h"
#include "sdlog.h"

#if __has_include("cyd4_config.h")
#include "cyd4_config.h"
#else
#include "cyd4_config.example.h"
#endif

namespace daily {
namespace {

constexpr const char* kDir = "/daily";
constexpr const char* kWifiFile = "/wifi.txt";
constexpr uint32_t kFirstTryMs = 15 * 1000;  // let the screen and radio settle first
constexpr uint32_t kRetryMs = 10 * 60 * 1000;
constexpr size_t kMaxBody = 32 * 1024;

ui::Daily g_daily;
char g_status[24] = "";
uint32_t g_next_ms = kFirstTryMs;

struct Network {
  char ssid[33];
  char pass[65];
};
constexpr int kMaxNetworks = 8;
Network g_nets[kMaxNetworks] = {{CYD4_WIFI_SSID, CYD4_WIFI_PASSWORD}};
int g_n_nets = CYD4_WIFI_SSID[0] ? 1 : 0;
int g_last_net = 0;  // the one that worked last time is tried first

// Reads one line without its line ending or trailing spaces. Returns false
// at the end of the file.
bool readLine(File& f, char* out, size_t cap) {
  if (!f.available()) return false;
  size_t n = 0;
  while (f.available()) {
    const int ch = f.read();
    if (ch < 0 || ch == '\n') break;
    if (ch != '\r' && n < cap - 1) out[n++] = (char)ch;
  }
  while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
  out[n] = '\0';
  return true;
}

// Reads the networks from /wifi.txt on the SD card, so a ready-made .bin
// works without rebuilding. Each network is a name line followed by a
// password line (left empty for an open network); empty lines before a name
// are skipped. Falls back to include/cyd4_config.h.
void loadWifi() {
  if (!sdlog::ready() || !SD.exists(kWifiFile)) return;
  File f = SD.open(kWifiFile);
  if (!f) return;
  int n = 0;
  char line[80];
  bool first = true;
  while (n < kMaxNetworks && readLine(f, line, sizeof(line))) {
    const char* name = line;
    if (first && strncmp(line, "\xEF\xBB\xBF", 3) == 0) name += 3;  // marker some editors add
    first = false;
    if (!name[0]) continue;
    Network& net = g_nets[n++];
    snprintf(net.ssid, sizeof(net.ssid), "%s", name);
    if (!readLine(f, line, sizeof(line))) line[0] = '\0';
    snprintf(net.pass, sizeof(net.pass), "%s", line);
  }
  f.close();
  if (n == 0) return;
  g_n_nets = n;
  if (g_last_net >= n) g_last_net = 0;
}

void copy(char* dst, size_t n, const char* src) {
  snprintf(dst, n, "%s", src ? src : "");
}

bool parse(const char* body, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, body, len)) return false;
  const char* date = doc["date"];
  if (!date || strlen(date) < 10) return false;

  ui::Daily& d = g_daily;
  copy(d.date, sizeof(d.date), date);
  copy(d.previous, sizeof(d.previous), doc["previous"] | "");
  d.total = doc["total"] | 0;
  d.added = doc["added"] | 0;
  d.changed = doc["changed"] | 0;
  d.removed = doc["removed"] | 0;
  d.more = doc["more"] | 0;
  d.n_items = 0;
  for (JsonObject it : doc["items"].as<JsonArray>()) {
    if (d.n_items >= ui::Daily::kMaxItems) break;
    ui::DailyItem& o = d.items[d.n_items++];
    const char* k = it["k"] | "~";
    o.kind = k[0];
    copy(o.what, sizeof(o.what), it["d"] | "");
    copy(o.fields, sizeof(o.fields), it["c"] | "");
  }
  d.n_spots = 0;
  for (JsonObject sp : doc["spots"].as<JsonArray>()) {
    if (d.n_spots >= ui::Daily::kMaxSpots) break;
    ui::DailySpot& o = d.spots[d.n_spots++];
    o.missions = sp["n"] | 0;
    o.days = sp["days"] | 0;
    copy(o.at, sizeof(o.at), sp["at"] | "");
    copy(o.last, sizeof(o.last), sp["last"] | "");
  }
  d.valid = true;
  return true;
}

// Saves one day's copy; never replaces a file that is already there.
void save(const String& body) {
  if (!sdlog::ready() || !g_daily.valid) return;
  if (!SD.exists(kDir)) SD.mkdir(kDir);
  char path[40];
  snprintf(path, sizeof(path), "%s/%s.json", kDir, g_daily.date);
  if (SD.exists(path)) return;
  File f = SD.open(path, FILE_WRITE);
  if (!f) return;
  f.print(body);
  f.close();
}

bool connect() {
  for (int i = 0; i < g_n_nets; i++) {
    const int idx = (g_last_net + i) % g_n_nets;
    WiFi.begin(g_nets[idx].ssid, g_nets[idx].pass[0] ? g_nets[idx].pass : nullptr);
    const uint32_t start = millis();
    while (millis() - start < 10000) {
      const wl_status_t st = WiFi.status();
      if (st == WL_CONNECTED) {
        g_last_net = idx;
        return true;
      }
      // "Not in range" is known early; no need to wait out the 10 s.
      if (st == WL_NO_SSID_AVAIL && millis() - start > 3000) break;
      delay(100);
    }
    WiFi.disconnect(false, false);
    delay(100);
  }
  return false;
}

// Plain HTTPS GET. HTTPClient is avoided on purpose: its cookie code links
// in libc date parsing that the classic ESP32 keeps in IRAM, which is full
// with WiFi + Bluetooth. HTTP/1.0 keeps the reply un-chunked.
bool download(String& body) {
  const char* url = CYD4_DAILY_URL;
  if (strncmp(url, "https://", 8) != 0) return false;
  const char* host_start = url + 8;
  const char* slash = strchr(host_start, '/');
  char host[64];
  snprintf(host, sizeof(host), "%.*s", slash ? (int)(slash - host_start) : (int)strlen(host_start), host_start);
  const char* path = slash ? slash : "/";

  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  client.setTimeout(10);
  if (!client.connect(host, 443)) return false;
  client.print("GET ");
  client.print(path);
  client.print(" HTTP/1.0\r\nHost: ");
  client.print(host);
  client.print("\r\nUser-Agent: drone-log-cyd4\r\nConnection: close\r\n\r\n");

  // Status line, then headers up to the blank line.
  char line[128];
  size_t n = client.readBytesUntil('\n', line, sizeof(line) - 1);
  line[n] = '\0';
  const bool ok = strncmp(line, "HTTP/1.", 7) == 0 && strncmp(line + 9, "200", 3) == 0;
  if (!ok) {
    log_w("daily download failed: %s", line);
    client.stop();
    return false;
  }
  while (client.connected() || client.available()) {
    n = client.readBytesUntil('\n', line, sizeof(line) - 1);
    if (n == 0 || (n == 1 && line[0] == '\r')) break;
  }
  body = "";
  body.reserve(2 * 1024);
  const uint32_t start = millis();
  while ((client.connected() || client.available()) && millis() - start < 15000) {
    while (client.available()) {
      if (body.length() >= kMaxBody) {
        client.stop();
        return false;
      }
      body += (char)client.read();
    }
    delay(1);
  }
  client.stop();
  return body.length() > 0;
}

}  // namespace

bool configured() { return g_n_nets > 0; }

void begin() {
  loadWifi();
  copy(g_status, sizeof(g_status), configured() ? "not synced yet" : "WiFi not set");
  if (!sdlog::ready() || !SD.exists(kDir)) return;
  // File names are dates, so the largest name is the newest copy.
  File dir = SD.open(kDir);
  char newest[40] = "";
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    if (!f.isDirectory() && strcmp(f.name(), newest) > 0) copy(newest, sizeof(newest), f.name());
    f.close();
  }
  dir.close();
  if (!newest[0]) return;
  char path[48];
  snprintf(path, sizeof(path), "%s/%s", kDir, newest);
  File f = SD.open(path);
  if (!f || f.size() > kMaxBody) return;
  String body = f.readString();
  f.close();
  if (parse(body.c_str(), body.length())) snprintf(g_status, sizeof(g_status), "SD copy %s", g_daily.date + 5);
}

bool syncNow(uint32_t now_ms) {
  loadWifi();  // the card may have been changed since boot
  if (!configured()) {
    copy(g_status, sizeof(g_status), "WiFi not set");
    return false;
  }
  String body;
  // The secure download doesn't fit in memory next to Bluetooth, so both
  // listeners stop until it is done.
  rx::pauseWifi();
  rx::stopBle();
  const bool joined = connect();
  bool ok = joined && download(body);
  log_i("daily: joined %d, downloaded %d, free %u", joined, ok, (unsigned)ESP.getFreeHeap());
  WiFi.disconnect(false, false);

  ok = ok && parse(body.c_str(), body.length());
  if (ok) {
    save(body);
    snprintf(g_status, sizeof(g_status), "synced %s", g_daily.date + 5);
    g_next_ms = now_ms + CYD4_DAILY_CHECK_HOURS * 3600UL * 1000UL;
  } else {
    copy(g_status, sizeof(g_status), joined ? "download failed" : "couldn't join WiFi");
    g_next_ms = now_ms + kRetryMs;
  }
  body = String();
  rx::resumeWifi();
  rx::begin(2);  // Bluetooth back on; the main loop keeps retrying if this fails
  return ok;
}

bool tick(uint32_t now_ms) {
  if (!configured() || (int32_t)(now_ms - g_next_ms) < 0) return false;
  syncNow(now_ms);
  return true;
}

const ui::Daily& get() { return g_daily; }
const char* status() { return g_status; }

}  // namespace daily
