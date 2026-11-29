#include "ui_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace tinymlops {
namespace {

// Classic 5x7 ASCII font, characters 32..126, one byte per column, bit 0 = top row.
const uint8_t kFont[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00}, {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00}, {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06}, {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04},
    {0x40, 0x40, 0x40, 0x40, 0x40}, {0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78},
    {0x7F, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x20}, {0x38, 0x44, 0x44, 0x48, 0x7F},
    {0x38, 0x54, 0x54, 0x54, 0x18}, {0x08, 0x7E, 0x09, 0x01, 0x02}, {0x0C, 0x52, 0x52, 0x52, 0x3E},
    {0x7F, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7D, 0x40, 0x00}, {0x20, 0x40, 0x44, 0x3D, 0x00},
    {0x7F, 0x10, 0x28, 0x44, 0x00}, {0x00, 0x41, 0x7F, 0x40, 0x00}, {0x7C, 0x04, 0x18, 0x04, 0x78},
    {0x7C, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38}, {0x7C, 0x14, 0x14, 0x14, 0x08},
    {0x08, 0x14, 0x14, 0x18, 0x7C}, {0x7C, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x20},
    {0x04, 0x3F, 0x44, 0x40, 0x20}, {0x3C, 0x40, 0x40, 0x20, 0x7C}, {0x1C, 0x20, 0x40, 0x20, 0x1C},
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, {0x44, 0x28, 0x10, 0x28, 0x44}, {0x0C, 0x50, 0x50, 0x50, 0x3C},
    {0x44, 0x64, 0x54, 0x4C, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00}, {0x00, 0x00, 0x7F, 0x00, 0x00},
    {0x00, 0x41, 0x36, 0x08, 0x00}, {0x08, 0x04, 0x08, 0x10, 0x08},
};

constexpr uint16_t kBlack = rgb565(0, 0, 0);
constexpr uint16_t kWhite = rgb565(255, 255, 255);
constexpr uint16_t kGrey = rgb565(140, 148, 160);
constexpr uint16_t kHeaderBg = rgb565(16, 42, 84);
constexpr uint16_t kFooterBg = rgb565(14, 16, 26);
constexpr uint16_t kRule = rgb565(44, 54, 78);
constexpr uint16_t kCyan = rgb565(110, 220, 255);
constexpr uint16_t kGreen = rgb565(70, 220, 110);
constexpr uint16_t kAmber = rgb565(255, 190, 60);
constexpr uint16_t kRed = rgb565(255, 90, 90);
constexpr uint16_t kBarBg = rgb565(36, 40, 52);

constexpr int kHeaderH = 28;
constexpr int kFooterY = 172;

void copy(char* dst, size_t n, const char* src) {
  snprintf(dst, n, "%s", src ? src : "");
}

void draw_centered(Surface& s, int y, const char* text, int scale, uint16_t fg, uint16_t bg) {
  ui_draw_text(s, (kScreenW - ui_text_width(text, scale)) / 2, y, text, scale, fg, bg);
}

}  // namespace

bool UiHeader::operator==(const UiHeader& o) const { return strcmp(wifi, o.wifi) == 0; }

bool UiPrediction::operator==(const UiPrediction& o) const {
  return seq == o.seq && (seq != 0 || strcmp(hint, o.hint) == 0);
}

bool UiFooter::operator==(const UiFooter& o) const {
  return strcmp(model, o.model) == 0 && slot == o.slot && version == o.version && strcmp(sha8, o.sha8) == 0 &&
         bist_passed == o.bist_passed && bist_total == o.bist_total && bitexact == o.bitexact &&
         integrity_ok == o.integrity_ok && strcmp(ota, o.ota) == 0;
}

int ui_text_width(const char* text, int scale) { return (int)strlen(text) * 6 * scale; }

void ui_draw_text(Surface& s, int x, int y, const char* text, int scale, uint16_t fg, uint16_t bg) {
  for (; *text; ++text, x += 6 * scale) {
    unsigned char c = (unsigned char)*text;
    if (c < 32 || c > 126) c = '?';
    const uint8_t* glyph = kFont[c - 32];
    s.fill_rect(x, y, 6 * scale, 8 * scale, bg);
    for (int col = 0; col < 5; ++col) {
      for (int row = 0; row < 7;) {  // one rectangle per vertical run of lit pixels
        if (!(glyph[col] & (1 << row))) {
          ++row;
          continue;
        }
        int end = row;
        while (end < 7 && (glyph[col] & (1 << end))) ++end;
        s.fill_rect(x + col * scale, y + row * scale, scale, (end - row) * scale, fg);
        row = end;
      }
    }
  }
}

void ui_draw_header(Surface& s, const UiHeader& h) {
  s.fill_rect(0, 0, kScreenW, kHeaderH, kHeaderBg);
  ui_draw_text(s, 6, 6, "TinyMLOps", 2, kWhite, kHeaderBg);
  ui_draw_text(s, kScreenW - 6 - ui_text_width(h.wifi, 1), 10, h.wifi, 1, kCyan, kHeaderBg);
}

void ui_draw_prediction(Surface& s, const UiPrediction& p) {
  s.fill_rect(0, kHeaderH, kScreenW, kFooterY - kHeaderH, kBlack);
  if (p.seq == 0) {
    draw_centered(s, 64, "READY", 4, kGreen, kBlack);
    draw_centered(s, 112, "draw a digit at", 1, kGrey, kBlack);
    draw_centered(s, 126, p.hint[0] ? p.hint : "(waiting for WiFi)", 1, kWhite, kBlack);
    draw_centered(s, 146, "or send INFER: over serial", 1, kGrey, kBlack);
    return;
  }
  char buf[24];
  const uint16_t tone = p.confidence >= 80.f ? kGreen : p.confidence >= 50.f ? kAmber : kRed;

  snprintf(buf, sizeof(buf), "%d", p.pred);
  ui_draw_text(s, p.pred >= 10 ? 6 : 14, 38, buf, p.pred >= 10 ? 7 : 13, kWhite, kBlack);

  const int x = 104;
  ui_draw_text(s, x, 38, "CONFIDENCE", 1, kGrey, kBlack);
  snprintf(buf, sizeof(buf), "%.1f%%", (double)p.confidence);
  ui_draw_text(s, x, 50, buf, 3, tone, kBlack);

  ui_draw_text(s, x, 84, "LATENCY", 1, kGrey, kBlack);
  const double ms = (double)p.latency_us / 1000.0;
  snprintf(buf, sizeof(buf), ms < 100.0 ? "%.2f ms" : "%.0f ms", ms);
  ui_draw_text(s, x, 96, buf, 2, kWhite, kBlack);

  ui_draw_text(s, x, 122, "INPUT", 1, kGrey, kBlack);
  ui_draw_text(s, x, 134, p.source, 2, kCyan, kBlack);

  const int bar_x = 12, bar_w = kScreenW - 24;
  float c = p.confidence < 0.f ? 0.f : p.confidence > 100.f ? 100.f : p.confidence;
  const int fill = (int)(bar_w * c / 100.f + 0.5f);
  s.fill_rect(bar_x, 158, bar_w, 8, kBarBg);
  s.fill_rect(bar_x, 158, fill, 8, tone);
}

void ui_draw_footer(Surface& s, const UiFooter& f) {
  s.fill_rect(0, kFooterY, kScreenW, kScreenH - kFooterY, kFooterBg);
  s.fill_rect(0, kFooterY, kScreenW, 1, kRule);
  char buf[80];  // sized for the worst-case numbers; the screen fits 38 small characters

  snprintf(buf, sizeof(buf), "%.19s", f.model);
  ui_draw_text(s, 6, kFooterY + 7, buf, 2, kWhite, kFooterBg);

  if (f.slot == 'F') snprintf(buf, sizeof(buf), "built-in  sha %s", f.sha8);
  else snprintf(buf, sizeof(buf), "slot %c  v%ld  sha %s", f.slot, (long)f.version, f.sha8);
  ui_draw_text(s, 6, kFooterY + 28, buf, 1, kGrey, kFooterBg);

  const bool ok = f.bist_total > 0 && f.bist_passed == f.bist_total && f.bitexact == f.bist_total && f.integrity_ok;
  snprintf(buf, sizeof(buf), "TEST %d/%d  EXACT %d/%d  SHA %s", f.bist_passed, f.bist_total, f.bitexact,
           f.bist_total, f.integrity_ok ? "OK" : "BAD");
  ui_draw_text(s, 6, kFooterY + 41, buf, 1, ok ? kGreen : kRed, kFooterBg);

  snprintf(buf, sizeof(buf), "OTA %.34s", f.ota[0] ? f.ota : "-");
  ui_draw_text(s, 6, kFooterY + 54, buf, 1, kAmber, kFooterBg);
}

void ui_draw_splash(Surface& s, const char* line1, const char* line2) {
  s.fill_rect(0, 0, kScreenW, kScreenH, kBlack);
  draw_centered(s, 70, "TinyMLOps", 3, kWhite, kBlack);
  draw_centered(s, 104, "KD student on ESP32", 1, kGrey, kBlack);
  char buf[40];
  copy(buf, sizeof(buf), line1);
  draw_centered(s, 140, buf, 2, kCyan, kBlack);
  copy(buf, sizeof(buf), line2);
  draw_centered(s, 166, buf, 1, kGrey, kBlack);
}

bool hex_pixels_to_int8(const char* hex, size_t n_pixels, float scale, int zero_point, int8_t* out) {
  if (!hex || !out || scale <= 0.f || strlen(hex) != 2 * n_pixels) return false;
  for (size_t i = 0; i < n_pixels; ++i) {
    int v = 0;
    for (int k = 0; k < 2; ++k) {
      const char c = hex[2 * i + k];
      int d;
      if (c >= '0' && c <= '9') d = c - '0';
      else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
      else return false;
      v = v * 16 + d;
    }
    long q = lroundf((float)v / 255.f / scale) + zero_point;
    if (q < -128) q = -128;
    if (q > 127) q = 127;
    out[i] = (int8_t)q;
  }
  return true;
}

void softmax_percent(const int8_t* logits, int n, float scale, int zero_point, float* out) {
  if (n <= 0) return;
  float mx = -1e30f;
  for (int i = 0; i < n; ++i) {
    out[i] = (float)(logits[i] - zero_point) * scale;
    if (out[i] > mx) mx = out[i];
  }
  float sum = 0.f;
  for (int i = 0; i < n; ++i) {
    out[i] = expf(out[i] - mx);
    sum += out[i];
  }
  for (int i = 0; i < n; ++i) out[i] = 100.f * out[i] / sum;
}

}  // namespace tinymlops
