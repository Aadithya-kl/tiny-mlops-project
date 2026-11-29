// Small web interface served by the ESP32 itself, once the OTA agent has joined WiFi:
//
//   GET  /        page with a drawing canvas; each stroke is classified ON THE DEVICE
//   POST /infer   body = 784 grey pixels as 1568 hex chars (00 background .. ff stroke)
//                 -> {"pred":7,"confidence":98.4,"latency_us":12340,"probs":[...],"model":"model-v701"}
//   GET  /status  active model, slot, version, SHA-256, self-test, OTA and WiFi state as JSON
//   POST /ota     check for a new model now (same as the serial OTA command / BOOT button)
//
// Plain HTTP on the local network, no login: it is a demo page, and none of the endpoints can
// change the firmware or bypass the update checks.
#ifndef TINYMLOPS_WEB_UI_H_
#define TINYMLOPS_WEB_UI_H_

#include "deployment.h"

namespace tinymlops {

// Call from loop(). Starts the server the first time WiFi is connected, then serves requests.
void web_poll(Deployment& deployment, const char* firmware_version);

}  // namespace tinymlops

#endif  // TINYMLOPS_WEB_UI_H_
