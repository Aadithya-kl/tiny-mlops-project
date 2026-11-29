#include "web_ui.h"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>

#include "display.h"
#include "ota_agent.h"
#include "ui_render.h"
#include "web_page.h"

namespace tinymlops {
namespace {

constexpr size_t kMaxPixels = 4096;

WebServer g_server(80);
Deployment* g_dep = nullptr;
const char* g_fw = "";
bool g_started = false;
int8_t g_image[kMaxPixels];

void send_json(int code, const char* json) {
  g_server.sendHeader("Cache-Control", "no-store");
  g_server.send(code, "application/json", json);
}

void handle_index() { g_server.send_P(200, "text/html; charset=utf-8", kIndexHtml); }

void handle_infer() {
  const size_t pixels = g_dep->image_size();
  const String body = g_server.arg("plain");
  if (pixels == 0 || pixels > kMaxPixels ||
      !hex_pixels_to_int8(body.c_str(), pixels, g_dep->input_scale(), g_dep->input_zero_point(), g_image)) {
    char err[80];
    snprintf(err, sizeof(err), "{\"error\":\"expected %u hex characters\"}", (unsigned)(2 * pixels));
    return send_json(400, err);
  }
  const InferenceResult r = g_dep->infer(g_image);
  if (!r.ok) return send_json(500, "{\"error\":\"Invoke failed\"}");
  display_note_prediction(r, "web");

  float probs[kMaxClasses];
  softmax_percent(r.logits, r.num_classes, g_dep->output_scale(), g_dep->output_zero_point(), probs);
  char json[420];
  int n = snprintf(json, sizeof(json), "{\"pred\":%d,\"confidence\":%.2f,\"latency_us\":%lld,\"model\":\"%s\",\"probs\":[",
                   r.pred, r.confidence, (long long)r.latency_us, g_dep->state().tag);
  for (int i = 0; i < r.num_classes; ++i) n += snprintf(json + n, sizeof(json) - n, i ? ",%.2f" : "%.2f", probs[i]);
  snprintf(json + n, sizeof(json) - n, "]}");
  send_json(200, json);
}

void handle_status() {
  const ActiveState s = g_dep->state();
  const BistReport b = g_dep->last_bist();
  char json[640];
  snprintf(json, sizeof(json),
           "{\"firmware\":\"%s\",\"model\":\"%s\",\"slot\":\"%c\",\"version\":%ld,\"sha256\":\"%s\","
           "\"integrity_ok\":%s,\"bist_passed\":%d,\"bist_total\":%d,\"bitexact\":%d,\"bist_avg_us\":%.1f,"
           "\"ota_status\":\"%s\",\"ota_detail\":\"%s\",\"rssi\":%d,\"ip\":\"%s\",\"uptime_s\":%lu,\"heap_free\":%u}",
           g_fw, s.tag, s.slot, (long)s.version, s.sha, g_dep->integrity_ok() ? "true" : "false", b.passed, b.total,
           b.bitexact, b.avg_us, ota_last_status(), ota_last_detail(), (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), (unsigned long)(millis() / 1000), (unsigned)ESP.getFreeHeap());
  send_json(200, json);
}

void handle_ota() {
  ota_trigger();
  send_json(202, "{\"ok\":true}");
}

}  // namespace

void web_poll(Deployment& deployment, const char* firmware_version) {
  if (!g_started) {
    // The network stack only exists once the OTA agent has started WiFi; starting a server
    // before that crashes, so wait for the first connection.
    if (WiFi.status() != WL_CONNECTED) return;
    g_dep = &deployment;
    g_fw = firmware_version;
    g_server.on("/", HTTP_GET, handle_index);
    g_server.on("/infer", HTTP_POST, handle_infer);
    g_server.on("/status", HTTP_GET, handle_status);
    g_server.on("/ota", HTTP_POST, handle_ota);
    g_server.onNotFound([]() { send_json(404, "{\"error\":\"not found\"}"); });
    g_server.begin();
    g_started = true;
    Serial.printf("[WEB] READY http://%s/  (draw a digit; /status for JSON)\n", WiFi.localIP().toString().c_str());
  }
  g_server.handleClient();
}

}  // namespace tinymlops
