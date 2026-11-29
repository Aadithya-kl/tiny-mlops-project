// 240x240 IPS status display (ST7789, the 7-pin SPI module without a CS pin).
//
//   Display pin   ESP32 pin (change with -DTINYMLOPS_TFT_* in platformio.ini)
//   GND           GND
//   VCC           3V3          (not 5V / VIN)
//   SCL           GPIO18       SPI clock
//   SDA           GPIO23       SPI data (MOSI)
//   RES           GPIO4        reset
//   DC            GPIO16       data / command   (GPIO2 stays free: it is the status LED)
//   BLK           GPIO17       backlight, driven HIGH (may also be left unconnected)
//
// All drawing happens in display_poll(), called from loop(). Other tasks only leave notes
// (display_note_*), so the OTA task on core 0 never touches the SPI bus.
// Built with -DTINYMLOPS_DISPLAY=0 every function here does nothing.
#ifndef TINYMLOPS_DISPLAY_H_
#define TINYMLOPS_DISPLAY_H_

#include "deployment.h"
#include "model_runtime.h"

namespace tinymlops {

void display_begin(const char* firmware_version);  // reset + init the panel, show the boot screen
void display_note_prediction(const InferenceResult& r, const char* source);  // loop() task only
void display_note_ota(const char* status, const char* detail);               // any task
void display_poll(Deployment& deployment);  // redraws whatever changed; cheap when nothing did
int display_rotate();                       // turn the picture 90 degrees; returns the new 0..3

}  // namespace tinymlops

#endif  // TINYMLOPS_DISPLAY_H_
