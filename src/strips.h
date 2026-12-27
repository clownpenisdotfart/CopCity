// Draws a full ui screen through a small fixed buffer, a strip at a time.
//
// A whole 240x135 screen needs 65 KB in one piece (32 KB in 256 colours), and
// the classic ESP32 doesn't have that left once WiFi and Bluetooth are up.
// Here the same screen is drawn several times, each time keeping only the
// rows of one strip, so 7 KB is enough and nothing is allocated at runtime.
#pragma once

#include "ui.h"

class StripRenderer {
 public:
  StripRenderer() {
    canvas_.setColorDepth(16);
    view_.setColorDepth(16);
  }

  // Calls draw(canvas) once per strip and pushes the result to dst, scaled
  // up, with the screen's top left corner at (x, y).
  template <typename Draw>
  void render(lgfx::LovyanGFX& dst, int x, int y, int scale, Draw draw) {
    for (int y0 = 0; y0 < ui::kH; y0 += kRows) {
      const int rows = ui::kH - y0 < kRows ? ui::kH - y0 : kRows;
      // The canvas claims to be full height, but only rows inside the clip
      // rectangle are ever written, and those land in buf_.
      canvas_.setBuffer((uint8_t*)((uintptr_t)buf_ - y0 * ui::kW * sizeof(uint16_t)), ui::kW, ui::kH, 16);
      canvas_.setClipRect(0, y0, ui::kW, rows);
      draw(canvas_);
      view_.setBuffer(buf_, ui::kW, rows, 16);
      view_.setPivot(ui::kW / 2.0f, rows / 2.0f);
      view_.pushRotateZoom(&dst, x + ui::kW * scale / 2.0f, y + (y0 + rows / 2.0f) * scale, 0, scale, scale);
    }
  }

 private:
  static constexpr int kRows = 15;
  uint16_t buf_[ui::kW * kRows];
  ui::Canvas canvas_;
  ui::Canvas view_;
};
