// Host-side driver for firmware_esp32/lib/tinymlops_core, compiled with g++ by
// tests/test_firmware_core.py so the exact C++ that runs on the ESP32 is unit-tested on a PC.
//
//   core_cli sha <file> <chunk>                         streaming SHA-256 (chunk = bytes per update)
//   core_cli pack <file>                                parse a TMV1 vector pack -> JSON summary
//   core_cli manifest <file> <cur_ver> <cur_sha> <fw> <ops> <max_bytes>   parse + decide
//   core_cli cmpver <a> <b>
//   core_cli ui <ready|result|splash> <out.ppm>         draw a display screen into a 240x240 image
//   core_cli quant <hex pixels> <scale> <zero_point>    web page pixels -> int8 model input
//   core_cli softmax <scale> <zero_point> <logit>...    int8 logits -> percentages
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "manifest.h"
#include "sha256.h"
#include "ui_render.h"
#include "vector_pack.h"

using namespace tinymlops;

static std::vector<uint8_t> slurp(const char* path) {
  std::vector<uint8_t> d;
  FILE* f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + n);
  fclose(f);
  return d;
}

// The display as an in-memory image; counts anything drawn outside the screen.
struct Canvas : Surface {
  std::vector<uint16_t> px = std::vector<uint16_t>(kScreenW * kScreenH, 0xF81F);  // magenta = never drawn
  long clipped = 0;
  void fill_rect(int x, int y, int w, int h, uint16_t c) override {
    for (int j = y; j < y + h; ++j)
      for (int i = x; i < x + w; ++i) {
        if (i < 0 || j < 0 || i >= kScreenW || j >= kScreenH) { ++clipped; continue; }
        px[(size_t)j * kScreenW + i] = c;
      }
  }
};

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const std::string cmd = argv[1];
  if (cmd == "sha" && argc == 4) {
    const auto d = slurp(argv[2]);
    const size_t chunk = (size_t)atoi(argv[3]);
    Sha256 s;
    for (size_t i = 0; i < d.size(); i += chunk) s.update(d.data() + i, d.size() - i < chunk ? d.size() - i : chunk);
    char hex[65];
    s.final_hex(hex);
    printf("%s\n", hex);
    return 0;
  }
  if (cmd == "pack" && argc == 3) {
    const auto d = slurp(argv[2]);
    VectorSet v;
    const PackError e = parse_vector_pack(d.data(), d.size(), &v);
    if (e != PackError::kOk) { printf("{\"error\":\"%s\"}\n", pack_error_name(e)); return 0; }
    long img_sum = 0, logit_sum = 0;
    for (size_t i = 0; i < (size_t)v.count * v.image_size; ++i) img_sum += v.images[i];
    for (size_t i = 0; i < (size_t)v.count * v.num_classes; ++i) logit_sum += v.expected_logits[i];
    printf("{\"count\":%u,\"image_size\":%u,\"num_classes\":%u,\"input_scale\":%.9g,\"input_zero_point\":%d,"
           "\"output_scale\":%.9g,\"output_zero_point\":%d,\"labels\":[",
           v.count, v.image_size, v.num_classes, v.input_scale, v.input_zero_point, v.output_scale,
           v.output_zero_point);
    for (int i = 0; i < v.count; ++i) printf(i ? ",%u" : "%u", v.labels[i]);
    printf("],\"image_sum\":%ld,\"logit_sum\":%ld,\"last_pixel\":%d}\n", img_sum, logit_sum,
           v.image(v.count - 1)[v.image_size - 1]);
    return 0;
  }
  if (cmd == "manifest" && argc == 8) {
    auto d = slurp(argv[2]);
    d.push_back(0);
    Manifest m;
    const ManifestError e = parse_manifest(reinterpret_cast<const char*>(d.data()), &m);
    if (e != ManifestError::kOk) { printf("{\"parse\":\"%s\"}\n", manifest_error_name(e)); return 0; }
    const OtaDecision dec = decide_update(m, atoi(argv[3]), argv[4], argv[5], argv[6], atoi(argv[7]));
    const char* act = dec.action == OtaAction::kUpdate ? "update" : dec.action == OtaAction::kUpToDate ? "up_to_date" : "reject";
    printf("{\"parse\":\"ok\",\"version\":%d,\"tag\":\"%s\",\"model_size\":%d,\"model_sha256\":\"%s\","
           "\"model_url\":\"%s\",\"int8_accuracy\":%.6f,\"action\":\"%s\",\"reason\":\"%s\"}\n",
           (int)m.version, m.tag, (int)m.model_size, m.model_sha256, m.model_url, m.int8_accuracy, act, dec.reason);
    return 0;
  }
  if (cmd == "ui" && argc == 4) {
    Canvas c;
    const std::string mode = argv[2];
    if (mode == "splash") {
      ui_draw_splash(c, "self-test...", "firmware 2.1.0");
    } else {
      UiHeader h;
      snprintf(h.wifi, sizeof(h.wifi), "192.168.137.25");
      UiPrediction p;
      snprintf(p.hint, sizeof(p.hint), "http://192.168.137.25");
      if (mode == "result") {
        p.seq = 1; p.pred = 7; p.confidence = 98.4f; p.latency_us = 12340;
        snprintf(p.source, sizeof(p.source), "web");
      }
      UiFooter f;
      snprintf(f.model, sizeof(f.model), "model-v701");
      f.slot = 'A'; f.version = 701; snprintf(f.sha8, sizeof(f.sha8), "6f50a2f7");
      f.bist_passed = f.bist_total = f.bitexact = 10; f.integrity_ok = true;
      snprintf(f.ota, sizeof(f.ota), "UP_TO_DATE same_version");
      ui_draw_header(c, h);
      ui_draw_prediction(c, p);
      ui_draw_footer(c, f);
    }
    long undrawn = 0;
    FILE* out = fopen(argv[3], "wb");
    if (!out) return 2;
    fprintf(out, "P6\n%d %d\n255\n", kScreenW, kScreenH);
    for (uint16_t v : c.px) {
      if (v == 0xF81F) ++undrawn;
      const uint8_t rgb[3] = {(uint8_t)((v >> 11) << 3), (uint8_t)(((v >> 5) & 0x3F) << 2), (uint8_t)((v & 0x1F) << 3)};
      fwrite(rgb, 1, 3, out);
    }
    fclose(out);
    printf("{\"clipped\":%ld,\"undrawn\":%ld}\n", c.clipped, undrawn);
    return 0;
  }
  if (cmd == "quant" && argc == 5) {
    const size_t n = strlen(argv[2]) / 2;
    std::vector<int8_t> q(n + 1);
    if (!hex_pixels_to_int8(argv[2], n, (float)atof(argv[3]), atoi(argv[4]), q.data())) { printf("error\n"); return 0; }
    for (size_t i = 0; i < n; ++i) printf(i ? ",%d" : "%d", q[i]);
    printf("\n");
    return 0;
  }
  if (cmd == "softmax" && argc > 4) {
    std::vector<int8_t> logits;
    for (int i = 4; i < argc; ++i) logits.push_back((int8_t)atoi(argv[i]));
    std::vector<float> p(logits.size());
    softmax_percent(logits.data(), (int)logits.size(), (float)atof(argv[2]), atoi(argv[3]), p.data());
    for (size_t i = 0; i < p.size(); ++i) printf(i ? ",%.4f" : "%.4f", p[i]);
    printf("\n");
    return 0;
  }
  if (cmd == "cmpver" && argc == 4) {
    printf("%d\n", compare_versions(argv[2], argv[3]));
    return 0;
  }
  return 2;
}
