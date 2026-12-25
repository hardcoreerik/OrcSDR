#include "http_pages.hpp"

#include <string>

#include "driver.hpp"

namespace orcsdr::pi {
namespace http {

std::string index_page() {
  return R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>OrcSDR Pi</title>
<style>
:root { color-scheme: dark; }
body { background:#101418; color:#d7e0e8; font:14px/1.5 system-ui, sans-serif; margin:0; padding:16px; }
h1 { font-size:18px; margin:0 0 12px; }
.grid { display:grid; grid-template-columns:repeat(auto-fit, minmax(260px, 1fr)); gap:12px; }
.card { background:#161c22; border:1px solid #232c35; border-radius:8px; padding:12px; }
.card h2 { font-size:12px; text-transform:uppercase; letter-spacing:.06em; color:#7d8b99; margin:0 0 8px; }
table { width:100%; border-collapse:collapse; }
td { padding:2px 0; vertical-align:top; }
td.k { color:#7d8b99; width:44%; }
label { display:block; margin:6px 0 2px; color:#7d8b99; font-size:12px; }
input, select { width:100%; box-sizing:border-box; background:#0d1116; color:#d7e0e8; border:1px solid #2a343e;
  border-radius:4px; padding:5px 6px; font:inherit; }
button { margin-top:10px; background:#1f6feb; color:#fff; border:0; border-radius:4px; padding:7px 14px; font:inherit; cursor:pointer; }
#status { margin-top:12px; color:#7d8b99; min-height:1.4em; }
</style>
</head>
<body>
<h1>OrcSDR Pi</h1>
<div class="grid">
  <div class="card">
    <h2>Receiver</h2>
    <table id="info"></table>
  </div>
  <div class="card">
    <h2>Tune</h2>
    <form id="tune">
      <label for="frequency">Frequency (Hz)</label>
      <input id="frequency" name="frequency" type="number" min="1" step="1">
      <label for="rate">Sample rate (S/s)</label>
      <input id="rate" name="rate" type="number" min="1" step="1">
      <label for="ppm">PPM</label>
      <input id="ppm" name="ppm" type="number" min="-200" max="200" step="1">
      <label for="gain_mode">Gain</label>
      <select id="gain_mode" name="gain_mode">
        <option value="auto">Auto (RTL AGC)</option>
        <option value="manual">Manual</option>
      </select>
      <label for="gain">Gain (0.1 dB)</label>
      <input id="gain" name="gain" type="number" step="1">
      <label for="agc">RTL AGC</label>
      <select id="agc" name="agc">
        <option value="off">Off</option>
        <option value="on">On</option>
      </select>
      <label for="bias">Bias tee (3.3 V, accessory)</label>
      <select id="bias" name="bias">
        <option value="off">Off</option>
        <option value="on">On</option>
      </select>
      <button type="submit">Apply</button>
    </form>
  </div>
  <div class="card">
    <h2>rtl_tcp server</h2>
    <table id="server"></table>
    <form id="rtltcp">
      <label for="rtl_tcp">Serve the dongle over rtl_tcp</label>
      <select id="rtl_tcp" name="rtl_tcp">
        <option value="off">Off</option>
        <option value="on">On</option>
      </select>
      <button type="submit">Apply</button>
    </form>
  </div>
</div>
<div id="status"></div>
<script>
const rows = (table, pairs) => {
  document.getElementById(table).innerHTML =
      pairs.map(([k, v]) => `<tr><td class="k">${k}</td><td>${v}</td></tr>`).join("");
};
const mhz = (hz) => (hz / 1e6).toFixed(6) + " MHz";

async function refresh() {
  const s = await (await fetch("/api/status")).json();
  rows("info", [
    ["Dongle", s.present ? (s.manufacturer + " " + s.product) : "none detected"],
    ["Serial", s.serial || "-"],
    ["Tuner", s.tuner + " (" + s.tuner_type + ")"],
    ["Gain steps", s.gain_count],
    ["Frequency", mhz(s.frequency_hz)],
    ["Rate", s.sample_rate_sps + " S/s"],
    ["Gain", s.gain_manual ? (s.gain_tenths_db / 10).toFixed(1) + " dB" : "auto"],
    ["RTL AGC", s.agc ? "on" : "off"],
    ["Bias tee", s.bias_tee ? "on" : "off"],
    ["PPM", s.ppm],
  ]);
  rows("server", [
    ["Enabled", s.rtl_tcp.enabled ? "yes" : "no"],
    ["Bind", s.rtl_tcp.bind + ":" + s.rtl_tcp.port],
    ["State", s.rtl_tcp.state],
    ["Client", s.rtl_tcp.client_active ? "connected" : "idle"],
    ["Accepted / refused", s.rtl_tcp.clients_accepted + " / " + s.rtl_tcp.clients_refused],
    ["Bytes sent", s.rtl_tcp.bytes_sent],
    ["IQ overrun", s.rtl_tcp.iq_overrun_bytes],
    ["Samples delivered", s.samples_delivered],
    ["Last error", s.last_error || "-"],
  ]);
  for (const id of ["frequency", "rate", "ppm", "gain"]) {
    const field = document.getElementById(id);
    if (document.activeElement !== field) field.value = field.name === "frequency" ? s.frequency_hz
        : field.name === "rate" ? s.sample_rate_sps
        : field.name === "ppm" ? s.ppm : s.gain_tenths_db;
  }
  for (const id of ["gain_mode", "agc", "bias", "rtl_tcp"]) {
    const field = document.getElementById(id);
    if (document.activeElement !== field) {
      field.value = id === "gain_mode" ? (s.gain_manual ? "manual" : "auto")
          : id === "agc" ? (s.agc ? "on" : "off")
          : id === "bias" ? (s.bias_tee ? "on" : "off")
          : (s.rtl_tcp.enabled ? "on" : "off");
    }
  }
}

async function post(form) {
  const body = new URLSearchParams(new FormData(form)).toString();
  await fetch(form.id, { method: "POST", headers: {"Content-Type": "application/x-www-form-urlencoded"}, body });
  document.getElementById("status").textContent = "applied";
  await refresh();
}

document.getElementById("tune").addEventListener("submit", (e) => { e.preventDefault(); post(e.target); });
document.getElementById("rtltcp").addEventListener("submit", (e) => { e.preventDefault(); post(e.target); });
refresh();
setInterval(refresh, 1000);
</script>
</body>
</html>
)HTML";
}

}  // namespace http
}  // namespace orcsdr::pi
