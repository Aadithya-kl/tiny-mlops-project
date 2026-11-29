// The drawing page served at "/". Kept in flash; everything it needs is in this one file, so it
// works on a phone hotspot with no internet.
#ifndef TINYMLOPS_WEB_PAGE_H_
#define TINYMLOPS_WEB_PAGE_H_

#include <pgmspace.h>

namespace tinymlops {

const char kIndexHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, user-scalable=no">
<title>TinyMLOps: draw a digit</title>
<link rel="icon" href="data:,">
<style>
  :root { color-scheme: dark; --bg:#0b0f1a; --panel:#141a2a; --line:#27304a; --text:#e8ecf5; --dim:#8c94a8;
          --accent:#6edcff; --good:#46dc6e; --warn:#ffbe3c; --bad:#ff5a5a; }
  * { box-sizing: border-box; }
  body { margin:0; background:var(--bg); color:var(--text); font:15px/1.4 system-ui, sans-serif; }
  main { max-width:720px; margin:0 auto; padding:16px; }
  h1 { font-size:20px; margin:4px 0 2px; }
  p.sub { margin:0 0 14px; color:var(--dim); }
  .grid { display:grid; gap:14px; grid-template-columns:repeat(auto-fit, minmax(280px, 1fr)); }
  .card { background:var(--panel); border:1px solid var(--line); border-radius:12px; padding:14px; }
  canvas#pad { width:100%; aspect-ratio:1; background:#000; border-radius:8px; touch-action:none; display:block;
               cursor:crosshair; }
  .row { display:flex; gap:10px; align-items:center; margin-top:10px; }
  button { background:#1d2740; color:var(--text); border:1px solid var(--line); border-radius:8px;
           padding:9px 14px; font:inherit; cursor:pointer; }
  button:hover { border-color:var(--accent); }
  canvas#seen { width:56px; height:56px; image-rendering:pixelated; border:1px solid var(--line); border-radius:4px;
                margin-left:auto; background:#000; }
  .big { display:flex; align-items:baseline; gap:14px; }
  #pred { font-size:84px; font-weight:700; line-height:1; min-width:56px; }
  #conf { font-size:26px; font-weight:600; }
  #meta { color:var(--dim); margin:6px 0 10px; min-height:1.4em; }
  .bar { display:grid; grid-template-columns:14px 1fr 52px; gap:8px; align-items:center; margin:3px 0; }
  .bar i { display:block; height:10px; background:#232b42; border-radius:5px; overflow:hidden; }
  .bar b { display:block; height:100%; width:0; background:var(--accent); transition:width .15s; }
  .bar.top b { background:var(--good); }
  .bar span:last-child { text-align:right; color:var(--dim); font-variant-numeric:tabular-nums; }
  dl { display:grid; grid-template-columns:auto 1fr; gap:4px 14px; margin:0; }
  dt { color:var(--dim); } dd { margin:0; overflow-wrap:anywhere; }
  .ok { color:var(--good); } .no { color:var(--bad); } .warn { color:var(--warn); }
</style>
</head>
<body>
<main>
  <h1>TinyMLOps on ESP32</h1>
  <p class="sub">Draw a digit. The ESP32 classifies it with the model it is running right now.</p>
  <div class="grid">
    <section class="card">
      <canvas id="pad" width="280" height="280"></canvas>
      <div class="row">
        <button id="clear">Clear</button>
        <span style="color:var(--dim)">what the model sees</span>
        <canvas id="seen" width="28" height="28"></canvas>
      </div>
    </section>
    <section class="card">
      <div class="big"><div id="pred">-</div><div id="conf"></div></div>
      <div id="meta">Waiting for a drawing.</div>
      <div id="bars"></div>
    </section>
    <section class="card" style="grid-column:1/-1">
      <dl id="status"><dt>Device</dt><dd>loading...</dd></dl>
      <div class="row"><button id="ota">Check for a new model</button><span id="otamsg" style="color:var(--dim)"></span></div>
    </section>
  </div>
</main>
<script>
const pad = document.getElementById('pad'), ctx = pad.getContext('2d', {willReadFrequently: true});
const seen = document.getElementById('seen'), sctx = seen.getContext('2d');
const $ = id => document.getElementById(id);
let drawing = false, last = null, busy = false, again = false, timer = null;

function reset() {
  ctx.fillStyle = '#000'; ctx.fillRect(0, 0, 280, 280);
  sctx.fillStyle = '#000'; sctx.fillRect(0, 0, 28, 28);
  $('pred').textContent = '-'; $('conf').textContent = ''; $('meta').textContent = 'Waiting for a drawing.';
  bars(null);
}
function pos(e) {
  const r = pad.getBoundingClientRect();
  return {x: (e.clientX - r.left) * 280 / r.width, y: (e.clientY - r.top) * 280 / r.height};
}
pad.addEventListener('pointerdown', e => { drawing = true; last = pos(e); pad.setPointerCapture(e.pointerId); dot(last); });
pad.addEventListener('pointermove', e => {
  if (!drawing) return;
  const p = pos(e);
  ctx.strokeStyle = '#fff'; ctx.lineWidth = 22; ctx.lineCap = ctx.lineJoin = 'round';
  ctx.beginPath(); ctx.moveTo(last.x, last.y); ctx.lineTo(p.x, p.y); ctx.stroke();
  last = p;
});
function dot(p) { ctx.fillStyle = '#fff'; ctx.beginPath(); ctx.arc(p.x, p.y, 11, 0, 7); ctx.fill(); }
function lift() { if (drawing) { drawing = false; clearTimeout(timer); timer = setTimeout(classify, 250); } }
pad.addEventListener('pointerup', lift); pad.addEventListener('pointercancel', lift);
$('clear').onclick = reset;

// MNIST framing: the digit is scaled to fit a 20x20 box and its centre of mass is placed at the
// centre of the 28x28 image. Returns 784 grey values (0 = background), or null if nothing is drawn.
function toMnist() {
  const src = ctx.getImageData(0, 0, 280, 280).data;
  let x0 = 280, y0 = 280, x1 = -1, y1 = -1;
  for (let y = 0; y < 280; y++) for (let x = 0; x < 280; x++) if (src[(y * 280 + x) * 4] > 40) {
    if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
  }
  if (x1 < 0) return null;
  const w = x1 - x0 + 1, h = y1 - y0 + 1, k = 20 / Math.max(w, h);
  const tmp = document.createElement('canvas'); tmp.width = tmp.height = 28;
  const t = tmp.getContext('2d', {willReadFrequently: true});
  t.imageSmoothingEnabled = true; t.imageSmoothingQuality = 'high';
  const place = (dx, dy) => {
    t.fillStyle = '#000'; t.fillRect(0, 0, 28, 28);
    t.drawImage(pad, x0, y0, w, h, 14 - w * k / 2 + dx, 14 - h * k / 2 + dy, w * k, h * k);
    return t.getImageData(0, 0, 28, 28).data;
  };
  let d = place(0, 0), m = 0, cx = 0, cy = 0;
  for (let y = 0; y < 28; y++) for (let x = 0; x < 28; x++) { const v = d[(y * 28 + x) * 4]; m += v; cx += v * x; cy += v * y; }
  if (m > 0) d = place(13.5 - cx / m, 13.5 - cy / m);
  const out = new Uint8Array(784);
  for (let i = 0; i < 784; i++) out[i] = d[i * 4];
  sctx.putImageData(t.getImageData(0, 0, 28, 28), 0, 0);
  return out;
}

function bars(probs) {
  let html = '', top = probs ? probs.indexOf(Math.max(...probs)) : -1;
  for (let i = 0; i < 10; i++) {
    const p = probs ? probs[i] : 0;
    html += `<div class="bar${i === top ? ' top' : ''}"><span>${i}</span><i><b style="width:${p}%"></b></i><span>${p.toFixed(1)}%</span></div>`;
  }
  $('bars').innerHTML = html;
}

async function classify() {
  if (busy) { again = true; return; }
  const px = toMnist();
  if (!px) return;
  busy = true;
  try {
    let hex = '';
    for (const v of px) hex += v.toString(16).padStart(2, '0');
    const r = await fetch('/infer', {method: 'POST', headers: {'Content-Type': 'text/plain'}, body: hex});
    const j = await r.json();
    if (j.error) throw new Error(j.error);
    $('pred').textContent = j.pred;
    $('conf').textContent = j.confidence.toFixed(1) + '%';
    $('conf').className = j.confidence >= 80 ? 'ok' : j.confidence >= 50 ? 'warn' : 'no';
    $('meta').textContent = `${(j.latency_us / 1000).toFixed(2)} ms on the ESP32 - ${j.model}`;
    bars(j.probs);
  } catch (e) {
    $('meta').textContent = 'No answer from the ESP32: ' + e.message;
  }
  busy = false;
  if (again) { again = false; classify(); }
}

function esc(s) { return String(s).replace(/[&<>"]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'}[c])); }
async function status() {
  try {
    const s = await (await fetch('/status')).json();
    const test = s.bist_total > 0 && s.bist_passed === s.bist_total && s.bitexact === s.bist_total;
    const rows = [
      ['Model', `${esc(s.model)} (${s.slot === 'F' ? 'built into the firmware' : 'slot ' + esc(s.slot) + ', version ' + s.version})`],
      ['SHA-256', `${esc(s.sha256)} <span class="${s.integrity_ok ? 'ok' : 'no'}">${s.integrity_ok ? 'verified' : 'MISMATCH'}</span>`],
      ['Self-test', `<span class="${test ? 'ok' : 'no'}">${s.bist_passed}/${s.bist_total} correct, ${s.bitexact}/${s.bist_total} bit-exact</span>, ${(s.bist_avg_us / 1000).toFixed(2)} ms average`],
      ['Last update check', `${esc(s.ota_status)} ${esc(s.ota_detail)}`],
      ['Device', `firmware ${esc(s.firmware)}, ${esc(s.ip)}, WiFi ${s.rssi} dBm, up ${s.uptime_s} s, ${Math.round(s.heap_free / 1024)} KB free`],
    ];
    $('status').innerHTML = rows.map(r => `<dt>${r[0]}</dt><dd>${r[1]}</dd>`).join('');
  } catch (e) {
    $('status').innerHTML = '<dt>Device</dt><dd class="no">not reachable</dd>';
  }
}
$('ota').onclick = async () => {
  $('otamsg').textContent = 'asked the device to check...';
  try { await fetch('/ota', {method: 'POST'}); } catch (e) { $('otamsg').textContent = 'not reachable'; }
  setTimeout(status, 4000);
};

reset(); status(); setInterval(status, 5000);
</script>
</body>
</html>
)HTML";

}  // namespace tinymlops

#endif  // TINYMLOPS_WEB_PAGE_H_
