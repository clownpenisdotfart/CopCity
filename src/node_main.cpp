// Headless fixed-node build: same receive-only Remote ID capture as the
// Cardputer, logging to SD and (when configured) uploading aircraft tracks
// to the collector behind the copcity.net live map. No screen or keyboard.

#include <Arduino.h>

#include "drones.h"
#include "odid.h"
#include "rid_rx.h"
#include "sdlog.h"
#include "settings.h"
#include "uplink.h"
#include "usb_setup.h"

namespace {

constexpr uint32_t kLogIntervalMs = 1000;  // max one row per drone per second
constexpr uint32_t kExpireMs = 10 * 60 * 1000;
constexpr uint32_t kFlushMs = 2000;
constexpr uint32_t kSdRetryMs = 60000;  // a try without a card stalls the loop
constexpr uint32_t kStatusMs = 30000;

DroneTable g_table;
int64_t g_utc_base_s = 0;
uint32_t g_last_flush = 0;
uint32_t g_last_sd_try = 0;
uint32_t g_last_status = 0;
uint32_t g_last_heard = 0;

void processFrames(uint32_t now) {
  rx::Frame f;
  for (int i = 0; i < 128 && rx::receive(f); i++) {
    Drone* d = g_table.apply(f, now);
    g_last_heard = now;
    if (g_utc_base_s == 0 && d->s.system_valid && d->s.system_ts != 0) {
      g_utc_base_s = (int64_t)odid::kEpoch2019 + d->s.system_ts - now / 1000;
    }
  }
}

void logDetections(uint32_t now) {
  for (int i = 0; i < DroneTable::kMax; i++) {
    Drone* d = g_table.at(i);
    if (!d->used || !d->dirty || d->msg_count == 0) continue;
    if (d->last_logged_ms != 0 && now - d->last_logged_ms < kLogIntervalMs) continue;
    sdlog::write(*d, now, g_utc_base_s);
    uplink::queue(*d, now);
    d->last_logged_ms = now;
    d->dirty = false;
  }
}

// Status light: blue = needs setup, yellow = starting, green blink = last
// check-in worked, red = it failed. White flash = a drone was just heard.
// The DevKitC-1 has it on pin 48 or 38 depending on the version.
void showStatus(uint32_t now) {
#ifdef NODE_USB_SETUP
  static uint32_t last_color = UINT32_MAX;
  uint32_t color = 0;
  switch (uplink::state()) {
    case uplink::State::kNotSetUp: color = 0x000014; break;
    case uplink::State::kStarting: color = 0x100A00; break;
    case uplink::State::kFailing: color = 0x140000; break;
    case uplink::State::kOk: color = now % 3000 < 150 ? 0x001400 : 0; break;
  }
  if (g_last_heard != 0 && now - g_last_heard < 100) color = 0x202020;
  if (color == last_color) return;
  last_color = color;
  for (int pin : {48, 38}) rgbLedWrite(pin, color >> 16, color >> 8 & 0xFF, color & 0xFF);
#endif
}

}  // namespace

void setup() {
#ifdef NODE_BOARD_CYD
  // CYD: keep the screen backlight and the active-low RGB LED off.
  for (int pin : {21, 4, 16, 17}) pinMode(pin, OUTPUT);
  digitalWrite(21, LOW);
  for (int pin : {4, 16, 17}) digitalWrite(pin, HIGH);
#endif
#ifdef NODE_USB_SETUP
  Serial0.setRxBufferSize(1024);
  Serial0.begin(115200);
  Serial.setRxBufferSize(1024);
  Serial.setTxTimeoutMs(0);  // never wait for a computer that isn't reading
#endif
  Serial.begin(115200);
  delay(200);
  settings::begin();
  Serial.println("drone-log node: receive-only Remote ID logger");
  Serial.printf("SD: %s\n", sdlog::begin() ? sdlog::fileName() : "not found");
  const bool radio_ok = rx::begin();
  Serial.printf("radio: %s\n", radio_ok ? "ok" : "FAILED");
  usb_setup::begin(radio_ok);
  Serial.printf("upload: %s\n", uplink::enabled() ? "on" : "off (SD only)");
}

void loop() {
  const uint32_t now = millis();
  rx::tick(now);
  processFrames(now);
  logDetections(now);
  g_table.expire(now, kExpireMs);

  if (now - g_last_flush >= kFlushMs) {
    sdlog::flush();
    g_last_flush = now;
  }
  if (!sdlog::ready() && now - g_last_sd_try >= kSdRetryMs) {
    sdlog::begin();
    g_last_sd_try = now;
  }
  usb_setup::tick();
  uplink::tick(now);
  showStatus(now);
  if (now - g_last_status >= kStatusMs) {
    Serial.printf("ch%u aircraft:%d rows:%lu sent:%lu pending:%u failed:%lu dropped:%lu\n", rx::channel(),
                  g_table.count(), (unsigned long)sdlog::rows(), (unsigned long)uplink::sent(),
                  (unsigned)uplink::pending(), (unsigned long)uplink::failed(), (unsigned long)rx::droppedFrames());
    g_last_status = now;
  }
  delay(5);
}
