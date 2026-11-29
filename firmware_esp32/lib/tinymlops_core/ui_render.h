// Screen layout for the 240x240 status display, plus the small conversions the web drawing page
// needs. No Arduino dependencies: the ESP32 draws through an ST7789 Surface (src/display.cpp) and
// tests/test_firmware_core.py draws the same screens into an image on a PC.
//
//   y   0.. 27  header     "TinyMLOps" + WiFi state / IP address
//   y  28..171  prediction big digit, confidence, latency, where the image came from
//   y 172..239  footer     active model, slot/version/SHA, self-test result, last OTA result
#ifndef TINYMLOPS_UI_RENDER_H_
#define TINYMLOPS_UI_RENDER_H_

#include <stddef.h>
#include <stdint.h>

namespace tinymlops {

constexpr int kScreenW = 240;
constexpr int kScreenH = 240;

constexpr uint16_t rgb565(int r, int g, int b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Anything that can fill a rectangle with one RGB565 colour. Callers may pass rectangles that
// stick out of the screen; implementations clip.
class Surface {
 public:
  virtual ~Surface() {}
  virtual void fill_rect(int x, int y, int w, int h, uint16_t color) = 0;
};

struct UiHeader {
  char wifi[24] = {0};  // "192.168.1.7", "WiFi ...", "WiFi off"
  bool operator==(const UiHeader& o) const;
};

struct UiPrediction {
  uint32_t seq = 0;  // 0 = nothing classified yet
  int pred = -1;
  float confidence = 0.f;  // percent
  int64_t latency_us = 0;
  char source[12] = {0};  // "web", "serial", "selftest"
  char hint[40] = {0};    // shown while seq == 0, e.g. "http://192.168.1.7"
  bool operator==(const UiPrediction& o) const;
};

struct UiFooter {
  char model[24] = {0};
  char slot = 'F';
  int32_t version = 0;
  char sha8[9] = {0};
  int bist_passed = 0;
  int bist_total = 0;
  int bitexact = 0;
  bool integrity_ok = false;
  char ota[36] = {0};  // "UP_TO_DATE", "DOWNLOADING model-v702", ...
  bool operator==(const UiFooter& o) const;
};

// 5x7 font in a 6x8 cell, scaled by `scale`. Characters outside ASCII 32..126 draw as '?'.
void ui_draw_text(Surface& s, int x, int y, const char* text, int scale, uint16_t fg, uint16_t bg);
int ui_text_width(const char* text, int scale);

void ui_draw_header(Surface& s, const UiHeader& h);
void ui_draw_prediction(Surface& s, const UiPrediction& p);
void ui_draw_footer(Surface& s, const UiFooter& f);
void ui_draw_splash(Surface& s, const char* line1, const char* line2);

// Web drawing page -> model input. `hex` holds n_pixels grey values (2 hex chars each, 00 = black
// background, ff = full stroke); each becomes round(p / 255 / scale) + zero_point, clamped to
// int8. Returns false unless hex is exactly 2 * n_pixels hex digits.
bool hex_pixels_to_int8(const char* hex, size_t n_pixels, float scale, int zero_point, int8_t* out);

// Softmax over dequantized int8 logits, in percent (sums to 100).
void softmax_percent(const int8_t* logits, int n, float scale, int zero_point, float* out);

}  // namespace tinymlops

#endif  // TINYMLOPS_UI_RENDER_H_
