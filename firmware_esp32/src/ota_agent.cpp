#include "ota_agent.h"

#include <Arduino.h>
#include <FS.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <time.h>

#include <memory>

#include "ca_roots.h"
#include "manifest.h"
#include "sha256.h"

namespace tinymlops {
namespace {

Deployment* g_dep = nullptr;
ModelStore* g_store = nullptr;
OtaConfig g_cfg;
TaskHandle_t g_task = nullptr;
char g_last_status[24] = "NOT_RUN";
char g_last_detail[64] = "";
int32_t g_checks = 0;

constexpr size_t kManifestMax = 4096;
constexpr uint32_t kHttpTimeoutMs = 20000;

void event(const char* status, const char* detail) {
  if (g_cfg.on_event) g_cfg.on_event(status, detail);
}

void result(const char* status, const char* detail, int32_t version) {
  strlcpy(g_last_status, status, sizeof(g_last_status));
  strlcpy(g_last_detail, detail, sizeof(g_last_detail));
  event(status, detail);
  const ActiveState s = g_dep->state();
  Serial.printf("[TINYMLOPS_OTA_RESULT] STATUS=%s MANIFEST_VERSION=%ld ACTIVE_VERSION=%ld ACTIVE_SLOT=%c REASON=%s\n",
                status, (long)version, (long)s.version, s.slot, detail);
}

void blink(int times, int on_ms, int off_ms) {
  if (g_cfg.led_pin < 0) return;
  for (int i = 0; i < times; ++i) {
    digitalWrite(g_cfg.led_pin, HIGH);
    delay(on_ms);
    digitalWrite(g_cfg.led_pin, LOW);
    delay(off_ms);
  }
  digitalWrite(g_cfg.led_pin, HIGH);  // steady ON = a self-tested model is running
}

bool wifi_up() {
  if (WiFi.status() == WL_CONNECTED) return true;
  Serial.printf("[OTA] WIFI connecting to \"%s\" ...\n", g_cfg.wifi_ssid);
  event("WIFI", "connecting");
  WiFi.mode(WIFI_STA);
  // Wokwi's virtual access point lives on channel 6; passing it skips the channel scan there.
  if (strcmp(g_cfg.wifi_ssid, "Wokwi-GUEST") == 0) WiFi.begin(g_cfg.wifi_ssid, g_cfg.wifi_password, 6);
  else WiFi.begin(g_cfg.wifi_ssid, g_cfg.wifi_password);
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) delay(250);
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[OTA] WIFI FAILED (check secrets.h SSID/password; the ESP32 needs 2.4 GHz)");
    return false;
  }
  Serial.printf("[OTA] WIFI_CONNECTED IP=%s RSSI=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  return true;
}

// TLS certificate validation needs the real date.
bool time_synced() {
  if (time(nullptr) > 1700000000) return true;
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  const uint32_t t0 = millis();
  while (time(nullptr) < 1700000000 && millis() - t0 < 20000) delay(250);
  const time_t now = time(nullptr);
  if (now < 1700000000) {
    Serial.println("[OTA] NTP FAILED - cannot validate HTTPS certificates without the date");
    return false;
  }
  struct tm tm_utc;
  gmtime_r(&now, &tm_utc);
  char buf[32];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
  Serial.printf("[OTA] TIME_SYNCED %s\n", buf);
  return true;
}

// One HTTPS connection that is kept open between requests to the same host.
//
// A release download is two requests: github.com answers with a redirect to its asset host, which
// serves the file. Opening a fresh connection for each one cost six TLS handshakes per update
// (manifest, model, vectors). A handshake is by far the slowest step, about 3 s on the board and
// close to a minute on the simulated ESP32, where the three downloads no longer fitted the
// simulator's 5-minute limit. With one connection per host an update needs two handshakes.
// HTTPClient reuses the session when the next URL has the same host and reconnects on its own
// when the server has closed it.
struct Conn {
  WiFiClientSecure client;
  HTTPClient http;
  Conn() {
    if (g_cfg.tls_insecure) client.setInsecure();
    else client.setCACert(kCaRoots);
    client.setTimeout(kHttpTimeoutMs / 1000);
    http.setReuse(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);  // followed by hand, see resolve()
    http.setTimeout(kHttpTimeoutMs);
    http.setUserAgent("tinymlops-esp32");
  }
  void close() {
    http.end();
    client.stop();
  }
  ~Conn() { close(); }
};

bool is_redirect(int code) { return code == 301 || code == 302 || code == 303 || code == 307 || code == 308; }

// Sends GET `url` on `c` and returns the HTTP status (negative = transport error).
//
// A TLS session needs a 16 KB receive buffer in one piece. In the simulator both sessions fit side
// by side; on a real board, with WiFi, the web server and the display running, the heap is too
// fragmented for a second one (largest free block about 40 KB). So when a request fails, the
// other connection is closed as well to make room, and the request is tried once more on a fresh
// connection. That also covers a kept-open connection the server has dropped.
int get(Conn& c, const char* url, Conn* other, const char* what) {
  static const char* kHeaders[] = {"Location"};
  int code = -1;
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (!c.http.begin(c.client, url)) return -1;
    c.http.collectHeaders(kHeaders, 1);
    code = c.http.GET();
    if (code > 0) break;
    char tls[80] = "";
    c.client.lastError(tls, sizeof(tls));
    Serial.printf("[OTA] HTTPS %s attempt %d failed: code=%d tls=\"%s\" heap free=%u largest_block=%u\n", what,
                  attempt + 1, code, tls, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    c.close();
    if (other) other->close();
  }
  return code;
}

// Asks `origin` where `url` really lives. Returns HTTP_CODE_OK with the address to download from
// in *location (the redirect target, or `url` itself if the host serves it directly).
int resolve(Conn& origin, const char* url, String* location, Conn* other) {
  const int code = get(origin, url, other, "lookup");
  if (is_redirect(code)) {
    *location = origin.http.header("Location");
    if (origin.http.getSize() == 0) origin.http.end();  // nothing left to read: keep the TLS session
    else origin.close();                                // a redirect with a body: start clean next time
    return location->length() ? HTTP_CODE_OK : -5;
  }
  origin.close();  // not a redirect: drop whatever body is on the wire
  if (code == HTTP_CODE_OK) *location = url;
  return code;
}

// GETs `url` on `c` and calls sink(chunk) per block. The connection stays open afterwards.
template <typename Sink>
int fetch(Conn& c, const char* url, int32_t max_bytes, Sink sink, int32_t* total, Conn* other) {
  String at = url;
  int code = get(c, at.c_str(), other, "download");
  for (int hop = 0; hop < 3 && is_redirect(code); ++hop) {  // a further redirect: follow it here
    at = c.http.header("Location");
    c.close();
    if (!at.length()) return -5;
    code = get(c, at.c_str(), other, "download");
  }
  if (code != HTTP_CODE_OK) {
    c.close();
    return code;
  }
  const int len = c.http.getSize();  // -1 when chunked
  if (len > max_bytes) {
    c.close();
    return -2;
  }
  WiFiClient* stream = c.http.getStreamPtr();
  uint8_t chunk[1024];
  int32_t got = 0;
  uint32_t last_data = millis();
  while (c.http.connected() && (len < 0 || got < len)) {
    const size_t avail = stream->available();
    if (avail) {
      size_t want = avail > sizeof(chunk) ? sizeof(chunk) : avail;
      if (len >= 0 && want > (size_t)(len - got)) want = (size_t)(len - got);
      const int n = stream->readBytes(chunk, want);
      if (n <= 0) break;
      if (got + n > max_bytes) {
        c.close();
        return -2;
      }
      if (!sink(chunk, (size_t)n)) {
        c.close();
        return -3;
      }
      got += n;
      last_data = millis();
    } else if (millis() - last_data > kHttpTimeoutMs) {
      break;
    } else {
      delay(2);
    }
  }
  *total = got;
  if (len >= 0 && got == len) {
    c.http.end();  // whole body read: the session can be reused
    return HTTP_CODE_OK;
  }
  c.close();
  return len < 0 ? HTTP_CODE_OK : -4;
}

// A downloaded file held in RAM until every connection is closed and it can be written to flash.
struct Blob {
  uint8_t* data = nullptr;
  size_t len = 0;
  ~Blob() { free(data); }
};

// Downloads `url` into RAM while hashing; true only if size and SHA-256 both match.
bool download(Conn& c, const char* what, const char* url, int32_t expect_size, const char* expect_sha, Blob* out) {
  out->len = 0;
  out->data = static_cast<uint8_t*>(malloc((size_t)expect_size));
  if (!out->data) {
    Serial.printf("[OTA] DOWNLOAD %s FAILED: no memory for %ld B\n", what, (long)expect_size);
    return false;
  }
  Sha256 sha;
  int32_t total = 0;
  const uint32_t t0 = millis();
  const int code = fetch(c, url, expect_size, [&](const uint8_t* d, size_t n) {
    if (out->len + n > (size_t)expect_size) return false;
    memcpy(out->data + out->len, d, n);
    out->len += n;
    sha.update(d, n);
    return true;
  }, &total, nullptr);
  char hex[65];
  sha.final_hex(hex);
  if (code != HTTP_CODE_OK || total != expect_size) {
    Serial.printf("[OTA] DOWNLOAD %s FAILED: http=%d bytes=%ld/%ld\n", what, code, (long)total, (long)expect_size);
    return false;
  }
  const bool ok = strcmp(hex, expect_sha) == 0;
  Serial.printf("[OTA] DOWNLOAD %s %ld B in %lu ms -> %s SHA256=%s\n", what, (long)total,
                (unsigned long)(millis() - t0), ok ? "SHA_OK" : "SHA_MISMATCH", hex);
  return ok;
}

// Writes a verified download to flash, then reads the file back and hashes what is actually
// stored, so a write that did not reach flash intact is caught here.
bool store(const char* what, const char* path, const Blob& blob, const char* expect_sha) {
  if (!g_store->write_file(path, blob.data, blob.len)) return false;
  File r = LittleFS.open(path, "r");
  const size_t stored = r ? r.size() : 0;
  Sha256 at_rest;
  uint8_t blk[512], head[8] = {0};
  size_t seen = 0;
  while (r) {  // until end of file, not until the reported size, so a wrong size shows up too
    const size_t n = r.read(blk, sizeof(blk));
    if (n == 0) break;
    if (seen == 0) memcpy(head, blk, n < sizeof(head) ? n : sizeof(head));
    at_rest.update(blk, n);
    seen += n;
  }
  if (r) r.close();
  char hex[65];
  at_rest.final_hex(hex);
  const bool intact = seen == blob.len && strcmp(hex, expect_sha) == 0;
  Serial.printf("[OTA] STORED %s size=%u read=%u head=%02x%02x%02x%02x%02x%02x%02x%02x -> %s SHA256=%s\n", what,
                (unsigned)stored, (unsigned)seen, head[0], head[1], head[2], head[3], head[4], head[5], head[6],
                head[7], intact ? "INTACT" : "CORRUPT", hex);
  return intact;
}

void check_once() {
  ++g_checks;
  Serial.printf("[OTA] CHECK #%ld manifest=%s\n", (long)g_checks, g_cfg.manifest_url);
  if (!wifi_up()) return result("ERROR", "wifi_unavailable", 0);
  event("CHECKING", "");
  if (!g_cfg.tls_insecure && !time_synced()) return result("ERROR", "ntp_failed", 0);

  // On the heap: two TLS client objects are too large for this task's stack.
  std::unique_ptr<Conn> origin(new Conn());  // the host in the URLs (github.com)
  std::unique_ptr<Conn> assets(new Conn());  // the host it redirects to

  // 1) manifest
  static char json[kManifestMax + 1];
  size_t jlen = 0;
  int32_t total = 0;
  String location;
  int code = resolve(*origin, g_cfg.manifest_url, &location, assets.get());
  if (code == HTTP_CODE_OK) {
    code = fetch(*assets, location.c_str(), kManifestMax, [&](const uint8_t* d, size_t n) {
      memcpy(json + jlen, d, n);
      jlen += n;
      return true;
    }, &total, origin.get());
  }
  json[jlen] = '\0';
  if (code != HTTP_CODE_OK) {
    char why[40];
    snprintf(why, sizeof(why), "manifest_http_%d", code);
    Serial.printf("[OTA] MANIFEST FAILED http=%d (no model published yet, or no internet)\n", code);
    return result("ERROR", why, 0);
  }
  Manifest m;
  const ManifestError me = parse_manifest(json, &m);
  if (me != ManifestError::kOk) return result("REJECTED", manifest_error_name(me), 0);
  Serial.printf("[OTA] MANIFEST version=%ld tag=%s model=%ld B sha=%.16s... int8_acc=%.2f%% min_fw=%s\n",
                (long)m.version, m.tag, (long)m.model_size, m.model_sha256, 100.f * m.int8_accuracy, m.min_firmware);

  // 2) decide
  const ActiveState cur = g_dep->state();
  // Loading a model needs it twice in RAM for a moment (download buffer, then the copy the
  // interpreter runs from) plus its vectors and working room, so that much must be free in total.
  // Both connections are open here, so their TLS buffers are already taken out of the number.
  // Whether one block is large enough is settled by the allocation itself: if it fails, the
  // update is abandoned and the active model stays. (An earlier rule, "largest block - 64 KB",
  // rejected an 18 KB model on a real board once WiFi and the web server had fragmented the heap.)
  const int32_t largest = (int32_t)ESP.getMaxAllocHeap(), free_heap = (int32_t)ESP.getFreeHeap();
  const int32_t max_model = (free_heap - 24 * 1024) / 2;
  Serial.printf("[OTA] HEAP free=%ld largest_block=%ld -> max_model=%ld B\n", (long)free_heap, (long)largest,
                (long)max_model);
  const OtaDecision d =
      decide_update(m, cur.version, cur.sha, g_cfg.firmware_version, g_cfg.supported_ops, max_model);
  Serial.printf("[OTA] DECISION %s (%s) current=%s v%ld\n",
                d.action == OtaAction::kUpdate ? "UPDATE" : d.action == OtaAction::kUpToDate ? "UP_TO_DATE" : "REJECT",
                d.reason, g_dep->model_name(), (long)cur.version);
  if (d.action == OtaAction::kUpToDate) return result("UP_TO_DATE", d.reason, m.version);
  if (d.action == OtaAction::kReject) return result("REJECTED", d.reason, m.version);

  // 3) download both files into RAM, close every connection, then write the idle slot
  const char slot = ModelStore::other_slot(cur.slot);
  char mpath[32], vpath[32];
  ModelStore::model_path(slot, mpath, sizeof(mpath));
  ModelStore::vectors_path(slot, vpath, sizeof(vpath));
  Serial.printf("[OTA] DOWNLOADING %s into slot %c\n", m.tag, slot);
  event("DOWNLOADING", m.tag);
  blink(2, 80, 80);
  bool ok;
  {
    String model_at, vectors_at;
    Blob model, vectors;
    ok = resolve(*origin, m.model_url, &model_at, assets.get()) == HTTP_CODE_OK &&
         resolve(*origin, m.vectors_url, &vectors_at, assets.get()) == HTTP_CODE_OK;
    if (!ok) Serial.println("[OTA] DOWNLOAD FAILED: could not resolve the release file addresses");
    origin.reset();  // done with the first host: frees its TLS buffers before the downloads
    ok = ok && download(*assets, "model", model_at.c_str(), m.model_size, m.model_sha256, &model) &&
         download(*assets, "vectors", vectors_at.c_str(), m.vectors_size, m.vectors_sha256, &vectors);
    assets.reset();  // nothing is written to flash while a connection is open
    ok = ok && store("model", mpath, model, m.model_sha256) && store("vectors", vpath, vectors, m.vectors_sha256);
  }
  if (!ok) {
    g_store->remove_slot(slot);
    blink(10, 50, 50);
    return result("REJECTED", "download_or_sha_failed", m.version);  // active model never touched
  }

  // 4) on-device self-test, then switch or roll back
  const CandidateResult c = g_dep->try_candidate(slot, m);
  if (c.activated) {
    Serial.printf("[OTA] ACTIVATED %s in slot %c: BIST %d/%d, bit-exact %d/%d, avg %.1f us\n", m.tag, slot,
                  c.bist.passed, c.bist.total, c.bist.bitexact, c.bist.total, c.bist.avg_us);
    g_dep->print_telemetry();
    blink(3, 200, 150);
    return result("UPDATED", c.reason, m.version);
  }
  Serial.printf("[OTA] ROLLBACK: candidate %s rejected (%s); still running %s\n", m.tag, c.reason, g_dep->model_name());
  g_store->remove_slot(slot);
  blink(10, 50, 50);
  result("ROLLED_BACK", c.reason, m.version);
}

void ota_task(void*) {
  for (;;) {
    check_once();
    // Sleep until the next interval, or until ota_trigger() wakes us.
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS((uint64_t)g_cfg.interval_s * 1000));
  }
}

}  // namespace

void ota_start(Deployment* deployment, ModelStore* store, const OtaConfig& cfg) {
  g_dep = deployment;
  g_store = store;
  g_cfg = cfg;
  Serial.printf("[OTA] ENABLED interval=%lus tls=%s manifest=%s\n", (unsigned long)cfg.interval_s,
                cfg.tls_insecure ? "INSECURE" : "verified", cfg.manifest_url);
  // The TLS handshake (certificate-chain signature checks) is CPU-bound for well over the task
  // watchdog's 5 s in the Wokwi simulator (CPU capped at ~8 MHz), starving core 0's idle task and
  // aborting the firmware. Stop the watchdog from checking IDLE0; the WiFi stack runs at a higher
  // priority on core 0, so it is unaffected.
  disableCore0WDT();
  // Core 0: the Arduino loop (serial commands) keeps running on core 1 during downloads.
  xTaskCreatePinnedToCore(ota_task, "ota", 16384, nullptr, 1, &g_task, 0);
}

void ota_trigger() {
  if (g_task) xTaskNotifyGive(g_task);
}

const char* ota_last_status() { return g_last_status; }
const char* ota_last_detail() { return g_last_detail; }

void ota_print_status() {
  Serial.printf("[OTA] STATUS last=%s reason=%s checks=%ld wifi=%s ip=%s\n", g_last_status, g_last_detail,
                (long)g_checks, WiFi.status() == WL_CONNECTED ? "connected" : "down",
                WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "-");
}

}  // namespace tinymlops
