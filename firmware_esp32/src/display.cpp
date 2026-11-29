#include "display.h"

#include <Arduino.h>

#ifndef TINYMLOPS_DISPLAY
#define TINYMLOPS_DISPLAY 1
#endif

#if TINYMLOPS_DISPLAY

#include <SPI.h>
#include <WiFi.h>

#include <string.h>

#include "ui_render.h"

#ifndef TINYMLOPS_TFT_SCLK
#define TINYMLOPS_TFT_SCLK 18
#endif
#ifndef TINYMLOPS_TFT_MOSI
#define TINYMLOPS_TFT_MOSI 23
#endif
#ifndef TINYMLOPS_TFT_RST
#define TINYMLOPS_TFT_RST 4
#endif
#ifndef TINYMLOPS_TFT_DC
#define TINYMLOPS_TFT_DC 16
#endif
#ifndef TINYMLOPS_TFT_BL
#define TINYMLOPS_TFT_BL 17  // -1 = backlight pin not connected
#endif
#ifndef TINYMLOPS_TFT_ROTATION
#define TINYMLOPS_TFT_ROTATION 0  // 0..3, quarter turns; the serial command ROTATE tries the next one
#endif
#ifndef TINYMLOPS_TFT_SPI_HZ
#define TINYMLOPS_TFT_SPI_HZ 27000000  // safe with ~20 cm jumper wires; the panel accepts up to 62.5 MHz
#endif

namespace tinymlops {
namespace {

// ST7789 commands
constexpr uint8_t kSwReset = 0x01, kSleepOut = 0x11, kNormalOn = 0x13, kInvertOn = 0x21, kDisplayOn = 0x29,
                  kColumnSet = 0x2A, kRowSet = 0x2B, kRamWrite = 0x2C, kMadCtl = 0x36, kColorMode = 0x3A;

// The controller drives 240x320; this glass shows 240 rows of it. When the scan direction is
// flipped, the visible rows start 80 into the controller's memory.
struct Rotation {
  uint8_t madctl;
  uint8_t x_offset;
  uint8_t y_offset;
};
constexpr Rotation kRotations[4] = {{0x00, 0, 0}, {0x60, 0, 0}, {0xC0, 0, 80}, {0xA0, 80, 0}};

// Modules without a CS pin only respond in SPI mode 3.
const SPISettings kSpi(TINYMLOPS_TFT_SPI_HZ, MSBFIRST, SPI_MODE3);

class St7789 : public Surface {
 public:
  void begin(int rotation) {
    pinMode(TINYMLOPS_TFT_DC, OUTPUT);
    pinMode(TINYMLOPS_TFT_RST, OUTPUT);
    SPI.begin(TINYMLOPS_TFT_SCLK, -1, TINYMLOPS_TFT_MOSI, -1);
    digitalWrite(TINYMLOPS_TFT_RST, HIGH);
    delay(10);
    digitalWrite(TINYMLOPS_TFT_RST, LOW);
    delay(20);
    digitalWrite(TINYMLOPS_TFT_RST, HIGH);
    delay(120);
    command(kSwReset);
    delay(150);
    command(kSleepOut);
    delay(120);
    const uint8_t rgb565_mode = 0x55;
    command(kColorMode, &rgb565_mode, 1);
    set_rotation(rotation);
    command(kInvertOn);  // IPS glass shows inverted colours without this
    command(kNormalOn);
    delay(10);
    fill_rect(0, 0, kScreenW, kScreenH, 0x0000);  // clear before the panel is lit
    command(kDisplayOn);
    delay(20);
    if (TINYMLOPS_TFT_BL >= 0) {
      pinMode(TINYMLOPS_TFT_BL, OUTPUT);
      digitalWrite(TINYMLOPS_TFT_BL, HIGH);
    }
  }

  void set_rotation(int rotation) {
    rotation_ = rotation & 3;
    command(kMadCtl, &kRotations[rotation_].madctl, 1);
  }
  int rotation() const { return rotation_; }

  void fill_rect(int x, int y, int w, int h, uint16_t color) override {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > kScreenW) w = kScreenW - x;
    if (y + h > kScreenH) h = kScreenH - y;
    if (w <= 0 || h <= 0) return;

    const int x0 = x + kRotations[rotation_].x_offset, x1 = x0 + w - 1;
    const int y0 = y + kRotations[rotation_].y_offset, y1 = y0 + h - 1;
    const uint8_t cols[4] = {(uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1};
    const uint8_t rows[4] = {(uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1};

    uint8_t block[128];  // 64 pixels, high byte first
    for (size_t i = 0; i < sizeof(block); i += 2) {
      block[i] = (uint8_t)(color >> 8);
      block[i + 1] = (uint8_t)color;
    }
    SPI.beginTransaction(kSpi);
    send_command(kColumnSet, cols, 4);
    send_command(kRowSet, rows, 4);
    send_command(kRamWrite, nullptr, 0);
    uint32_t bytes = (uint32_t)w * (uint32_t)h * 2;
    while (bytes) {
      const uint32_t n = bytes > sizeof(block) ? sizeof(block) : bytes;
      SPI.writeBytes(block, n);
      bytes -= n;
    }
    SPI.endTransaction();
  }

 private:
  void command(uint8_t cmd, const uint8_t* args = nullptr, size_t n = 0) {
    SPI.beginTransaction(kSpi);
    send_command(cmd, args, n);
    SPI.endTransaction();
  }
  // Leaves DC high (data) so pixel bytes can follow.
  void send_command(uint8_t cmd, const uint8_t* args, size_t n) {
    digitalWrite(TINYMLOPS_TFT_DC, LOW);
    SPI.transfer(cmd);
    digitalWrite(TINYMLOPS_TFT_DC, HIGH);
    if (n) SPI.writeBytes(args, n);
  }

  int rotation_ = 0;
};

St7789 g_panel;
bool g_started = false;

UiHeader g_header_shown;
UiPrediction g_pred, g_pred_shown;
UiFooter g_footer_shown;
bool g_force_redraw = true;
uint32_t g_last_pred_draw_ms = 0;
uint32_t g_last_status_ms = 0;

// Written by the OTA task (core 0), read by loop() (core 1).
portMUX_TYPE g_ota_mux = portMUX_INITIALIZER_UNLOCKED;
char g_ota_text[sizeof(UiFooter::ota)] = "starting";

}  // namespace

void display_begin(const char* firmware_version) {
  g_panel.begin(TINYMLOPS_TFT_ROTATION);
  g_started = true;
  char line[40];
  snprintf(line, sizeof(line), "firmware %s", firmware_version);
  ui_draw_splash(g_panel, "self-test...", line);
  Serial.printf("[DISPLAY] ST7789 240x240 SCL=%d SDA=%d RES=%d DC=%d BLK=%d ROTATION=%d\n", TINYMLOPS_TFT_SCLK,
                TINYMLOPS_TFT_MOSI, TINYMLOPS_TFT_RST, TINYMLOPS_TFT_DC, TINYMLOPS_TFT_BL, g_panel.rotation());
}

void display_note_prediction(const InferenceResult& r, const char* source) {
  if (!r.ok) return;
  ++g_pred.seq;
  if (g_pred.seq == 0) g_pred.seq = 1;
  g_pred.pred = r.pred;
  g_pred.confidence = r.confidence;
  g_pred.latency_us = r.latency_us;
  strlcpy(g_pred.source, source, sizeof(g_pred.source));
}

void display_note_ota(const char* status, const char* detail) {
  char text[sizeof(g_ota_text)];
  snprintf(text, sizeof(text), "%s %s", status, detail ? detail : "");
  portENTER_CRITICAL(&g_ota_mux);
  memcpy(g_ota_text, text, sizeof(g_ota_text));
  portEXIT_CRITICAL(&g_ota_mux);
}

void display_poll(Deployment& deployment) {
  if (!g_started) return;
  const uint32_t now = millis();

  // Status (header, footer, the address on the READY screen): look twice a second.
  if (g_force_redraw || now - g_last_status_ms >= 500) {
    g_last_status_ms = now;

    UiHeader header;
    const bool online = WiFi.status() == WL_CONNECTED;
    if (online) {
      strlcpy(header.wifi, WiFi.localIP().toString().c_str(), sizeof(header.wifi));
      snprintf(g_pred.hint, sizeof(g_pred.hint), "http://%s", header.wifi);
    } else {
      strlcpy(header.wifi, WiFi.getMode() == WIFI_MODE_NULL ? "WiFi off" : "WiFi ...", sizeof(header.wifi));
      g_pred.hint[0] = '\0';
    }
    if (g_force_redraw || !(header == g_header_shown)) {
      ui_draw_header(g_panel, header);
      g_header_shown = header;
    }

    UiFooter footer;
    const ActiveState state = deployment.state();
    const BistReport bist = deployment.last_bist();
    strlcpy(footer.model, state.slot == 'F' ? "factory model" : state.tag, sizeof(footer.model));
    footer.slot = state.slot;
    footer.version = state.version;
    strlcpy(footer.sha8, state.sha, sizeof(footer.sha8));
    footer.bist_passed = bist.passed;
    footer.bist_total = bist.total;
    footer.bitexact = bist.bitexact;
    footer.integrity_ok = deployment.integrity_ok();
    portENTER_CRITICAL(&g_ota_mux);
    memcpy(footer.ota, g_ota_text, sizeof(footer.ota));
    portEXIT_CRITICAL(&g_ota_mux);
    if (g_force_redraw || !(footer == g_footer_shown)) {
      ui_draw_footer(g_panel, footer);
      g_footer_shown = footer;
    }
  }

  // Prediction: at most ~8 redraws a second, so streaming hundreds of images over serial
  // (make hil) is not slowed down by the screen.
  if (g_force_redraw || (!(g_pred == g_pred_shown) && now - g_last_pred_draw_ms >= 120)) {
    g_last_pred_draw_ms = now;
    ui_draw_prediction(g_panel, g_pred);
    g_pred_shown = g_pred;
  }
  g_force_redraw = false;
}

int display_rotate() {
  if (!g_started) return -1;
  g_panel.set_rotation(g_panel.rotation() + 1);
  g_force_redraw = true;
  return g_panel.rotation();
}

}  // namespace tinymlops

#else  // TINYMLOPS_DISPLAY == 0

namespace tinymlops {
void display_begin(const char*) {}
void display_note_prediction(const InferenceResult&, const char*) {}
void display_note_ota(const char*, const char*) {}
void display_poll(Deployment&) {}
int display_rotate() { return -1; }
}  // namespace tinymlops

#endif
