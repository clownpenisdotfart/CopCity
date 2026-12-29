#include "uplink.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <string.h>

#include <atomic>

#include "rid_rx.h"
#include "sdlog.h"
#include "settings.h"

#if __has_include("node_config.h")
#include "node_config.h"
#else
#include "node_config.example.h"
#endif

namespace uplink {
namespace {

struct Det {
  uint32_t up_ms;
  char id[21];
  uint8_t transport;
  int8_t rssi;
  uint8_t ua_type;
  uint8_t status;
  double lat, lon;
  float alt_geo, height, speed, dir;
};

constexpr size_t kCap = 256;  // oldest entries are dropped if uploads fail
Det g_buf[kCap];
size_t g_head = 0;  // index of oldest
size_t g_count = 0;
uint32_t g_last_upload = 0;
uint32_t g_sent = 0;
uint32_t g_failed = 0;
uint32_t g_last_ok = 0;  // last successful check-in, or power-on
uint8_t g_fail_streak = 0;
bool g_checked_in = false;  // tried at least once since power-on
int g_last_net = 0;          // the network that worked last is tried first
std::atomic<uint8_t> g_reason{0};
uint8_t g_last_reason = 0;       // WiFi reason code of the latest failed join
char g_last_problem[32] = "";    // the latest failed check-in, for the server log
constexpr uint32_t kJoinMs = 20 * 1000;
constexpr uint32_t kFirstCheckInMs = 15 * 1000;
// Offline this long with settings in place: start over with a fresh radio.
constexpr uint32_t kRestartMs = 30 * 60 * 1000;
constexpr uint32_t kMaxBackoffMs = 5 * 60 * 1000;
constexpr uint32_t kHeartbeatMs = 5 * 60 * 1000;  // check in even when quiet

void appendNum(String& s, double v, int decimals) {
  if (isnan(v)) {
    s += "null";
  } else {
    s += String(v, decimals);
  }
}

void appendJsonString(String& s, const char* v) {
  s += '"';
  for (; *v; v++) {
    if (*v == '"' || *v == '\\') s += '\\';
    if ((uint8_t)*v >= 0x20) s += *v;
  }
  s += '"';
}

String buildBody(size_t n, uint32_t now_ms) {
  String s;
  s.reserve(256 + n * 170);
  s += "{\"uptime_ms\":";
  s += now_ms;
  s += ",\"reset\":\"";
  s += resetReason();
  s += "\",\"heap\":";
  s += ESP.getFreeHeap();
  s += ",\"heap_block\":";
  s += ESP.getMaxAllocHeap();
  s += ",\"failed\":";
  s += g_failed;
  s += ",\"problem\":";
  appendJsonString(s, g_last_problem);
  s += ",\"tracks\":[";
  for (size_t i = 0; i < n; i++) {
    const Det& d = g_buf[(g_head + i) % kCap];
    if (i) s += ',';
    s += "{\"up_ms\":";
    s += d.up_ms;
    s += ",\"id\":";
    appendJsonString(s, d.id);
    s += ",\"transport\":\"";
    s += rx::transportName(d.transport);
    s += "\",\"rssi\":";
    s += d.rssi;
    s += ",\"ua_type\":\"";
    s += odid::uaTypeName(d.ua_type);
    s += "\",\"status\":\"";
    s += odid::statusName(d.status);
    s += "\",\"lat\":";
    appendNum(s, d.lat, 7);
    s += ",\"lon\":";
    appendNum(s, d.lon, 7);
    s += ",\"alt_geo\":";
    appendNum(s, d.alt_geo, 1);
    s += ",\"height\":";
    appendNum(s, d.height, 1);
    s += ",\"speed\":";
    appendNum(s, d.speed, 2);
    s += ",\"dir\":";
    appendNum(s, d.dir, 0);
    s += '}';
  }
  s += "]}";
  return s;
}

// The WiFi library tries once and gives up (it only retries on the very first
// connection after power-on), and one try often fails on a busy or weak
// network. So keep trying each network for a while.
bool joinNetwork(const settings::Network& net) {
  const char* password = net.password[0] ? net.password : nullptr;
  WiFi.disconnect(false, false, 1000);
  delay(100);  // let a late "disconnected" event from before pass
  g_reason = 0;
  WiFi.begin(net.ssid, password);
  const uint32_t start = millis();
  while (millis() - start < kJoinMs) {
    if (WiFi.status() == WL_CONNECTED) return true;
    const uint8_t reason = g_reason.exchange(0);
    if (reason != 0) {
      g_last_reason = reason;
      delay(500);
      WiFi.begin(net.ssid, password);
    }
    delay(50);
  }
  return WiFi.status() == WL_CONNECTED;
}

// Joins the first network that answers. Returns "ok" or why the last one failed.
const char* connect() {
  static bool hooked = false;
  if (!hooked) {
    hooked = true;
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) { g_reason = info.wifi_sta_disconnected.reason; },
                 ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
  const char* result = "none";
  const int n = settings::networkCount();
  for (int i = 0; i < n; i++) {
    const int idx = (g_last_net + i) % n;
    g_last_reason = 0;
    if (joinNetwork(settings::network(idx))) {
      g_last_net = idx;
      return "ok";
    }
    switch (g_last_reason) {
      case WIFI_REASON_NO_AP_FOUND: result = "notfound"; break;
      case WIFI_REASON_AUTH_FAIL:
      case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_HANDSHAKE_TIMEOUT: result = "password"; break;
      default: result = "failed"; break;
    }
  }
  return result;
}

// Returns the HTTP status, or a negative number if the server wasn't reached.
int post(const String& body) {
  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  client.setHandshakeTimeout(20);  // seconds; the default is two minutes
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, NODE_INGEST_URL)) return -1;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + settings::token());
  const int code = http.POST(body);
  http.end();
  if (code < 200 || code >= 300) log_w("upload failed: HTTP %d", code);
  return code;
}

}  // namespace

const char* resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power";
    case ESP_RST_BROWNOUT: return "low-power";
    case ESP_RST_SW: return "self";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    default: return "other";
  }
}

bool enabled() { return settings::configured(); }

void queue(const Drone& src, uint32_t now_ms) {
  const odid::State& s = src.s;
  // Only aircraft with a position fix go on the map.
  if (!enabled() || !s.location_valid || isnan(s.lat) || isnan(s.lon)) return;
  if (g_count == kCap) {
    g_head = (g_head + 1) % kCap;
    g_count--;
  }
  Det& d = g_buf[(g_head + g_count) % kCap];
  g_count++;
  d.up_ms = now_ms;
  if (s.uas_id[0]) {
    memcpy(d.id, s.uas_id, sizeof(d.id));
  } else {
    snprintf(d.id, sizeof(d.id), "%02X%02X%02X%02X%02X%02X", src.mac[0], src.mac[1], src.mac[2], src.mac[3],
             src.mac[4], src.mac[5]);
  }
  d.transport = src.last_transport;
  d.rssi = src.rssi;
  d.ua_type = s.basic_valid ? s.ua_type : 0;
  d.status = s.status;
  d.lat = s.lat;
  d.lon = s.lon;
  d.alt_geo = s.alt_geo;
  d.height = s.height;
  d.speed = s.speed_h;
  d.dir = s.direction;
}

CheckIn checkIn(uint32_t now_ms) {
  CheckIn r = {"none", 0};
  if (!enabled()) return r;
  g_last_upload = now_ms;
  g_checked_in = true;

  const size_t n = g_count;
  const String body = buildBody(n, now_ms);

  rx::pauseWifi();
  r.wifi = connect();
  if (!strcmp(r.wifi, "ok")) r.http = post(body);
  WiFi.disconnect(false, false);
  rx::resumeWifi();

  if (r.http >= 200 && r.http < 300) {
    // Drop what we sent; anything queued meanwhile stays.
    g_head = (g_head + n) % kCap;
    g_count -= n;
    g_sent += n;
    g_fail_streak = 0;
    g_last_ok = millis();
    g_last_problem[0] = '\0';
  } else {
    g_failed++;
    if (g_fail_streak < 10) g_fail_streak++;
    snprintf(g_last_problem, sizeof(g_last_problem), "wifi-%s-%u-http-%d", r.wifi, g_last_reason, r.http);
    Serial.printf("check-in failed: %s\n", g_last_problem);
    if (g_fail_streak >= 2) rx::restartWifi();
  }
  return r;
}

bool tick(uint32_t now_ms) {
  if (!enabled()) return false;
  uint32_t wait = g_count > 0 ? NODE_UPLOAD_INTERVAL_S * 1000UL : kHeartbeatMs;
  if (!g_checked_in) {
    wait = kFirstCheckInMs;
  } else if (g_fail_streak > 0) {
    // Every try interrupts listening, so try less often while it keeps failing.
    wait = min((uint32_t)(NODE_UPLOAD_INTERVAL_S * 1000UL) << (g_fail_streak - 1), kMaxBackoffMs);
  }
  if (now_ms - g_last_upload < wait) return false;
  checkIn(now_ms);
  if (g_fail_streak > 0 && millis() - g_last_ok >= kRestartMs) {
    Serial.println("offline too long, restarting");
    sdlog::flush();
    ESP.restart();
  }
  return true;
}

State state() {
  if (!enabled()) return State::kNotSetUp;
  if (!g_checked_in) return State::kStarting;
  return g_fail_streak ? State::kFailing : State::kOk;
}

uint32_t sent() { return g_sent; }
uint32_t failed() { return g_failed; }
size_t pending() { return g_count; }

}  // namespace uplink
