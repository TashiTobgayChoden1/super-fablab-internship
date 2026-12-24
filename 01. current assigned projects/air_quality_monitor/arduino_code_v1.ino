#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Wire.h>

// ---------- EDIT THESE ----------
const char* WIFI_SSID     = "wifi name";
const char* WIFI_PASSWORD = "wifi password";
const char* HOSTNAME      = "airquality";
// --------------------------------

const uint8_t HM3301_ADDR = 0x40;
const uint8_t HM3301_SELECT_I2C = 0x88;
const unsigned long READ_INTERVAL_MS = 2000;

WebServer server(80);

struct Reading {
  bool valid = false;
  uint16_t pm1_std = 0, pm25_std = 0, pm10_std = 0;
  uint16_t pm1 = 0, pm25 = 0, pm10 = 0;
  uint16_t n03 = 0, n05 = 0, n10 = 0, n25 = 0, n50 = 0, n100 = 0;
  unsigned long timestamp = 0;
} reading;

unsigned long errorCount = 0;

// ---------------- HM3301 ----------------
bool hm3301Init() {
  Wire.beginTransmission(HM3301_ADDR);
  Wire.write(HM3301_SELECT_I2C);
  return Wire.endTransmission() == 0;
}

bool hm3301Read(Reading& r) {
  uint8_t buf[29];
  if (Wire.requestFrom(HM3301_ADDR, (uint8_t)29) != 29) return false;
  for (int i = 0; i < 29; i++) buf[i] = Wire.read();

  uint8_t sum = 0;
  for (int i = 0; i < 28; i++) sum += buf[i];
  if (sum != buf[28]) return false;

  auto u16 = [&](int i) { return (uint16_t)((buf[i] << 8) | buf[i + 1]); };
  r.pm1_std = u16(4);  r.pm25_std = u16(6);  r.pm10_std = u16(8);
  r.pm1     = u16(10); r.pm25     = u16(12); r.pm10     = u16(14);
  r.n03 = u16(16); r.n05 = u16(18); r.n10 = u16(20);
  r.n25 = u16(22); r.n50 = u16(24); r.n100 = u16(26);
  r.valid = true;
  r.timestamp = millis();
  return true;
}

// ---------------- AirWatch dashboard ----------------
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="theme-color" content="#102b38">
<title>AirWatch | Air Quality Monitoring</title>
<style>
:root{
  --bg:#f3f7f8;--panel:#ffffff;--navy:#102b38;--navy2:#173d4b;
  --teal:#13a88f;--teal2:#dff6f0;--text:#18313b;--muted:#71838b;
  --line:#e5edef;--green:#15966f;--yellow:#d69b18;--orange:#e47b32;
  --red:#d94d4d;--purple:#8555b5;--shadow:0 8px 28px rgba(20,55,67,.06);
}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font-family:Inter,system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
.topbar{background:var(--navy);color:#fff;padding:17px 24px}
.topinner{max-width:1180px;margin:auto;display:flex;align-items:center;justify-content:space-between;gap:16px}
.brand{display:flex;align-items:center;gap:12px}
.logo{width:40px;height:40px;border-radius:12px;background:#1c766e;display:grid;place-items:center;font-size:22px}
.brandname{font-size:20px;font-weight:800;letter-spacing:1.8px}
.brandtag{font-size:10px;color:#a9c5ca;letter-spacing:1.5px;margin-top:2px}
.topright{display:flex;align-items:center;gap:10px;flex-wrap:wrap}
.pill{display:inline-flex;align-items:center;gap:7px;padding:7px 11px;border-radius:30px;background:#1d4652;color:#d9f2ed;font-size:12px;font-weight:650}
.dot{width:8px;height:8px;border-radius:50%;background:#e2a83c}
.dot.online{background:#35d6a6;box-shadow:0 0 0 4px rgba(53,214,166,.13)}
main{max-width:1180px;margin:28px auto;padding:0 22px 36px}
.heading{display:flex;justify-content:space-between;align-items:flex-end;gap:16px;margin-bottom:22px}
h1{font-size:25px;margin:0 0 5px;color:var(--navy);letter-spacing:-.5px}
.subtitle{font-size:13px;color:var(--muted)}
.updated{font-size:12px;color:var(--muted);text-align:right}
.sectionlabel{font-size:11px;font-weight:800;letter-spacing:1.4px;color:#82949a;margin:24px 0 11px;text-transform:uppercase}
.panel{background:var(--panel);border:1px solid var(--line);border-radius:16px;box-shadow:var(--shadow)}
.overview{display:grid;grid-template-columns:1.25fr 2fr;gap:14px}
.primary{padding:23px 25px;color:#fff;background:linear-gradient(135deg,#123543,#1b5960);border:0;position:relative;overflow:hidden}
.primary:after{content:"";position:absolute;width:210px;height:210px;border:1px solid rgba(255,255,255,.09);border-radius:50%;right:-75px;top:-95px;box-shadow:0 0 0 25px rgba(255,255,255,.025),0 0 0 52px rgba(255,255,255,.02)}
.primary .eyebrow{font-size:11px;letter-spacing:1.5px;color:#b6d5d6;font-weight:750}
.bigvalue{font-size:65px;line-height:1.05;font-weight:750;letter-spacing:-3px;margin:17px 0 4px;font-variant-numeric:tabular-nums}
.unit{font-size:13px;color:#b9d1d3}
.quality{display:inline-flex;align-items:center;gap:8px;margin-top:18px;padding:8px 12px;border-radius:30px;background:rgba(255,255,255,.12);font-size:13px;font-weight:700}
.qualitydot{width:8px;height:8px;border-radius:50%;background:#35d6a6}
.primarynote{font-size:11px;color:#b6d0d2;margin-top:15px;max-width:300px;line-height:1.5}
.metrics{display:grid;grid-template-columns:repeat(3,1fr);gap:12px}
.metric{padding:19px 17px;min-height:150px}
.metrichead{display:flex;align-items:center;justify-content:space-between;gap:8px}
.metricname{font-size:12px;color:var(--muted);font-weight:700}
.metricicon{width:30px;height:30px;border-radius:9px;background:var(--teal2);color:#148b7b;display:grid;place-items:center;font-size:15px}
.metricvalue{font-size:32px;font-weight:750;letter-spacing:-1px;margin-top:20px;font-variant-numeric:tabular-nums}
.metricunit{font-size:11px;color:var(--muted);margin-top:2px}
.chartpanel{padding:20px 21px}
.paneltitle{font-size:14px;font-weight:750;color:var(--navy)}
.panelsub{font-size:11px;color:var(--muted);margin-top:4px}
.chartwrap{height:225px;margin-top:15px;position:relative}
canvas{width:100%;height:100%;display:block}
.legend{display:flex;gap:17px;flex-wrap:wrap;margin-top:8px}
.legend span{font-size:11px;color:var(--muted);display:flex;align-items:center;gap:6px}
.swatch{width:17px;height:3px;border-radius:3px;display:inline-block}
.lower{display:grid;grid-template-columns:1.2fr .8fr;gap:14px}
.tablepanel{padding:20px}
table{width:100%;border-collapse:collapse;margin-top:12px;font-size:12px}
td{padding:10px 5px;border-bottom:1px solid var(--line)}
td:last-child{text-align:right;font-weight:700;font-variant-numeric:tabular-nums}
tr:last-child td{border-bottom:0}
.particle{color:var(--muted)}
.systempanel{padding:20px}
.systemrow{display:flex;justify-content:space-between;align-items:center;padding:12px 0;border-bottom:1px solid var(--line);font-size:12px}
.systemrow:last-child{border:0}
.syslabel{color:var(--muted)}
.sysvalue{font-weight:700;display:flex;align-items:center;gap:7px}
.good{color:var(--green)}.bad{color:var(--red)}
.footer{text-align:center;color:#91a0a5;font-size:10px;letter-spacing:.7px;margin-top:25px}
.notice{display:none;padding:12px 14px;border-radius:10px;background:#fff0f0;color:#b33a3a;font-size:12px;margin-bottom:14px}
.logpanel{margin-bottom:4px}.loghead{display:flex;justify-content:space-between;align-items:flex-start;gap:18px;flex-wrap:wrap}.logactions{display:flex;gap:9px;flex-wrap:wrap}.actionbtn{border:0;border-radius:9px;padding:10px 14px;font:inherit;font-size:12px;font-weight:750;cursor:pointer}.primarybtn{background:#138f7e;color:white}.secondarybtn{background:#edf3f4;color:#29444d}.actionbtn:disabled{opacity:.45;cursor:not-allowed}.logstats{display:grid;grid-template-columns:repeat(3,1fr);gap:12px;margin:18px 0 12px}.logstats>div{background:#f5f8f9;border-radius:10px;padding:12px;display:flex;flex-direction:column;gap:7px}.logstats strong{font-size:13px;color:var(--navy)}.logstats strong.good{color:var(--green)}
.thresholdgrid{display:grid;grid-template-columns:repeat(2,1fr);gap:12px}
.thresholdcard{padding:16px 18px;border:1px solid var(--line);border-radius:12px;background:#fff}
.thresholdtop{display:flex;justify-content:space-between;align-items:center;gap:10px}
.thresholdname{font-size:13px;font-weight:800;color:var(--navy)}
.thresholdstatus{font-size:11px;font-weight:800;padding:5px 9px;border-radius:20px;background:#edf3f4;color:#53666d}
.thresholdstatus.normal{background:#e3f6ee;color:#147a57}.thresholdstatus.warning{background:#fff4d8;color:#956500}.thresholdstatus.high{background:#ffe5e5;color:#b53333}
.thresholdvalue{font-size:24px;font-weight:800;margin-top:12px;font-variant-numeric:tabular-nums}
.thresholdmeta{font-size:11px;color:var(--muted);margin-top:5px;line-height:1.5}
.thresholdnote{font-size:11px;color:var(--muted);line-height:1.6;margin-top:10px}
@media(max-width:560px){.thresholdgrid{grid-template-columns:1fr}}
@media(max-width:800px){.overview{grid-template-columns:1fr}.lower{grid-template-columns:1fr}.primary{min-height:220px}}
@media(max-width:560px){.logstats{grid-template-columns:1fr}.logactions{width:100%}.actionbtn{flex:1}.topbar{padding:14px 16px}main{padding:0 14px 25px;margin:20px auto}.heading{align-items:flex-start;flex-direction:column}h1{font-size:21px}.updated{text-align:left}.metrics{gap:8px}.metric{padding:14px 11px;min-height:128px}.metricvalue{font-size:25px;margin-top:17px}.metricname{font-size:11px}.bigvalue{font-size:57px}.chartpanel,.tablepanel,.systempanel{padding:16px}.brandname{font-size:17px}}
</style>
</head>
<body>
<header class="topbar">
  <div class="topinner">
    <div class="brand">
      <div class="logo">⌁</div>
      <div><div class="brandname">AIRWATCH</div><div class="brandtag">WIRELESS AIR QUALITY MONITORING</div></div>
    </div>
    <div class="topright">
      <div class="pill"><span class="dot" id="connectionDot"></span><span id="connectionText">CONNECTING</span></div>
      <div class="pill">XIAO ESP32S3 · HM3301</div>
    </div>
  </div>
</header>
<main>
  <div class="heading">
    <div><h1>Air Quality Dashboard</h1><div class="subtitle">Real-time particulate matter monitoring and system performance</div></div>
    <div class="updated">LAST UPDATE<br><strong id="lastUpdate">Waiting for sensor data</strong></div>
  </div>

  <div class="notice" id="notice">Sensor data is currently unavailable. Checking the HM3301 connection…</div>

  <div class="sectionlabel">Air quality overview</div>
  <section class="overview">
    <div class="panel primary" id="primaryCard">
      <div class="eyebrow">FINE PARTICULATE MATTER · PM2.5</div>
      <div class="bigvalue" id="pm25">--</div>
      <div class="unit">micrograms per cubic metre (µg/m³)</div>
      <div class="quality"><span class="qualitydot" id="qualityDot"></span><span id="quality">Awaiting readings</span></div>
      <div class="primarynote">PM2.5 represents fine particles with a diameter of 2.5 micrometres or smaller.</div>
    </div>
    <div class="metrics">
      <div class="panel metric">
        <div class="metrichead"><span class="metricname">PM1.0</span><span class="metricicon">◌</span></div>
        <div class="metricvalue" id="pm1">--</div><div class="metricunit">µg/m³</div>
      </div>
      <div class="panel metric">
        <div class="metrichead"><span class="metricname">PM2.5</span><span class="metricicon">◎</span></div>
        <div class="metricvalue" id="pm25small">--</div><div class="metricunit">µg/m³</div>
      </div>
      <div class="panel metric">
        <div class="metrichead"><span class="metricname">PM10</span><span class="metricicon">◉</span></div>
        <div class="metricvalue" id="pm10">--</div><div class="metricunit">µg/m³</div>
      </div>
    </div>
  </section>

  <div class="sectionlabel">Air quality thresholds</div>
  <section class="panel chartpanel">
    <div class="paneltitle">Live particle level indicators</div>
    <div class="panelsub">Live readings are compared with the monitoring bands below.</div>
    <div class="thresholdgrid" style="margin-top:14px">
      <div class="thresholdcard">
        <div class="thresholdtop"><span class="thresholdname">PM2.5</span><span class="thresholdstatus" id="pm25Status">Waiting for data</span></div>
        <div class="thresholdvalue"><span id="pm25ThresholdValue">--</span> <span class="metricunit">µg/m³</span></div>
        <div class="thresholdmeta">Normal: ≤15 · Warning: &gt;15 to 35 · High: &gt;35 µg/m³</div>
      </div>
      <div class="thresholdcard">
        <div class="thresholdtop"><span class="thresholdname">PM10</span><span class="thresholdstatus" id="pm10Status">Waiting for data</span></div>
        <div class="thresholdvalue"><span id="pm10ThresholdValue">--</span> <span class="metricunit">µg/m³</span></div>
        <div class="thresholdmeta">Normal: ≤45 · Warning: &gt;45 to 100 · High: &gt;100 µg/m³</div>
      </div>
    </div>
    <div class="thresholdnote">WHO 2021 24-hour air-quality guideline values: PM2.5 = 15 µg/m³ and PM10 = 45 µg/m³. These dashboard indicators classify individual live readings; they do not calculate a 24-hour average or establish compliance with the WHO guidelines. The warning/high bands above are practical AirWatch screening levels, not official WHO categories.
    </div>
  </section>

  <div class="sectionlabel">Historical data logging</div>
  <section class="panel chartpanel logpanel">
    <div class="loghead">
      <div><div class="paneltitle">Measurement data recorder</div>
      <div class="panelsub">Automatically records each valid sensor update in this browser, approximately every 2 seconds.</div></div>
      <div class="logactions">
        <button class="actionbtn primarybtn" id="downloadCsv" type="button">Download CSV</button>
        <button class="actionbtn secondarybtn" id="clearLog" type="button">Clear records</button>
      </div>
    </div>
    <div class="logstats">
      <div><span class="syslabel">Recorded measurements</span><strong id="recordCount">0</strong></div>
      <div><span class="syslabel">Logging status</span><strong id="loggingStatus" class="good">Recording automatically</strong></div>
      <div><span class="syslabel">Storage</span><strong>Browser on this device</strong></div>
    </div>
    <div class="panelsub" id="logMessage">Records are retained in this browser until cleared. Download regularly for backup.</div>
    <div class="paneltitle" style="margin-top:20px">Recent measurement records</div>
    <div class="panelsub">Latest 100 records are shown here. Download CSV to export the complete saved history.</div>
    <div style="overflow-x:auto;margin-top:10px">
      <table id="historyTable" style="min-width:620px;width:100%;border-collapse:collapse;font-size:12px">
        <thead><tr style="text-align:left;background:#f5f8f9">
          <th style="padding:10px 8px">Timestamp</th><th style="padding:10px 8px">PM1.0 (µg/m³)</th>
          <th style="padding:10px 8px">PM2.5 (µg/m³)</th><th style="padding:10px 8px">PM10 (µg/m³)</th>
        </tr></thead>
        <tbody id="historyTableBody"><tr><td colspan="4" style="padding:12px 8px;color:#71838b">No measurements recorded yet.</td></tr></tbody>
      </table>
    </div>
  </section>

  <div class="sectionlabel">Measurement trends</div>
  <section class="panel chartpanel">
    <div class="paneltitle">Live particulate matter trend</div>
    <div class="panelsub">Real-time sensor measurements · rolling history since page opened</div>
    <div class="chartwrap"><canvas id="chart"></canvas></div>
    <div class="legend">
      <span><i class="swatch" style="background:#18a58d"></i>PM1.0</span>
      <span><i class="swatch" style="background:#e2a33b"></i>PM2.5</span>
      <span><i class="swatch" style="background:#5489c7"></i>PM10</span>
    </div>
  </section>

  <div class="sectionlabel">Particle analysis and system diagnostics</div>
  <section class="lower">
    <div class="panel tablepanel">
      <div class="paneltitle">Particle count distribution</div>
      <div class="panelsub">Particle counts per 0.1 litre of sampled air</div>
      <table>
        <tr><td class="particle">Particles ≥ 0.3 µm</td><td id="n03">--</td></tr>
        <tr><td class="particle">Particles ≥ 0.5 µm</td><td id="n05">--</td></tr>
        <tr><td class="particle">Particles ≥ 1.0 µm</td><td id="n10">--</td></tr>
        <tr><td class="particle">Particles ≥ 2.5 µm</td><td id="n25">--</td></tr>
        <tr><td class="particle">Particles ≥ 5.0 µm</td><td id="n50">--</td></tr>
        <tr><td class="particle">Particles ≥ 10 µm</td><td id="n100">--</td></tr>
      </table>
    </div>
    <div class="panel systempanel">
      <div class="paneltitle">System diagnostics</div>
      <div class="panelsub">Wireless device and sensor communication status</div>
      <div class="systemrow"><span class="syslabel">Web connection</span><span class="sysvalue good" id="webStatus">Checking</span></div>
      <div class="systemrow"><span class="syslabel">HM3301 sensor</span><span class="sysvalue" id="sensorStatus">Waiting</span></div>
      <div class="systemrow"><span class="syslabel">Data refresh</span><span class="sysvalue">2 seconds</span></div>
      <div class="systemrow"><span class="syslabel">Device uptime</span><span class="sysvalue" id="uptime">--</span></div>
      <div class="systemrow"><span class="syslabel">Read errors</span><span class="sysvalue" id="errors">--</span></div>
    </div>
  </section>
  <div class="footer">AIRWATCH · INSTRUMENTATION &amp; CONTROL ENGINEERING · XIAO ESP32S3 + HM3301</div>
</main>

<script>
const history = [];
const MAX_POINTS = 150;
const COLORS = {pm1:'#18a58d', pm25:'#e2a33b', pm10:'#5489c7'};
const LOG_KEY = 'airwatch_measurement_log_v1';
let measurementLog = [];
try {
  const savedLog = localStorage.getItem(LOG_KEY);
  if (savedLog) measurementLog = JSON.parse(savedLog);
  if (!Array.isArray(measurementLog)) measurementLog = [];
} catch (e) { measurementLog = []; }

function renderHistoryTable() {
  const body = document.getElementById('historyTableBody');
  if (!body) return;
  const recent = measurementLog.slice(-100).reverse();
  if (!recent.length) {
    body.innerHTML = '<tr><td colspan="4" style="padding:12px 8px;color:#71838b">No measurements recorded yet. Waiting for valid sensor readings.</td></tr>';
    return;
  }
  body.innerHTML = recent.map(r => {
    const timestamp = new Date(r.timestamp).toLocaleString();
    return `<tr style="border-bottom:1px solid #e5edef"><td style="padding:9px 8px;white-space:nowrap">${timestamp}</td><td style="padding:9px 8px">${Number(r.pm1).toFixed(0)}</td><td style="padding:9px 8px">${Number(r.pm25).toFixed(0)}</td><td style="padding:9px 8px">${Number(r.pm10).toFixed(0)}</td></tr>`;
  }).join('');
}

function updateLogSummary(message) {
  setText('recordCount', measurementLog.length.toLocaleString());
  if (message) setText('logMessage', message);
  renderHistoryTable();
}

function saveMeasurement(d) {
  const row = {
    timestamp: new Date().toISOString(),
    pm1: Number(d.pm1), pm25: Number(d.pm25), pm10: Number(d.pm10)
  };
  measurementLog.push(row);
  // Keep the most recent 50,000 measurements to avoid unlimited browser storage use.
  if (measurementLog.length > 50000) measurementLog = measurementLog.slice(-50000);
  try {
    localStorage.setItem(LOG_KEY, JSON.stringify(measurementLog));
    updateLogSummary('Latest measurement saved in this browser. Download CSV regularly for a separate backup.');
  } catch (e) {
    measurementLog.pop();
    setText('logMessage', 'Browser storage is full or unavailable. Download existing records and clear the log.');
  }
}

function downloadCsv() {
  if (!measurementLog.length) {
    setText('logMessage', 'No measurements recorded yet. Keep the dashboard open while the sensor is connected.');
    return;
  }
  const rows = ['Timestamp (ISO 8601 UTC),PM1.0 (ug/m3),PM2.5 (ug/m3),PM10 (ug/m3)'];
  measurementLog.forEach(r => rows.push([r.timestamp,r.pm1,r.pm25,r.pm10].map(v => '"' + String(v).replace(/"/g,'""') + '"').join(',')));
  const blob = new Blob(['\uFEFF' + rows.join('\r\n')], {type:'text/csv;charset=utf-8;'});
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = 'AirWatch_Data_' + new Date().toISOString().replace(/[:.]/g,'-') + '.csv';
  document.body.appendChild(a); a.click(); a.remove();
  URL.revokeObjectURL(url);
  setText('logMessage', 'CSV download requested. Keep a backup of the downloaded file.');
}

document.getElementById('downloadCsv').addEventListener('click', downloadCsv);
document.getElementById('clearLog').addEventListener('click', () => {
  if (!confirm('Delete all saved AirWatch measurements from this browser? Download a CSV backup first if you need these records.')) return;
  measurementLog = [];
  try { localStorage.removeItem(LOG_KEY); } catch(e) {}
  updateLogSummary('All saved measurements were cleared from this browser. New readings will be recorded automatically.');
});
updateLogSummary('Saved browser records are loaded. New valid measurements will be added automatically.');

function airLevel(v) {
  if (v <= 12) return {name:'Good', color:'#35d6a6'};
  if (v <= 35.4) return {name:'Moderate', color:'#f1c75b'};
  if (v <= 55.4) return {name:'Unhealthy for sensitive groups', color:'#f39a55'};
  if (v <= 150.4) return {name:'Unhealthy', color:'#ef6969'};
  if (v <= 250.4) return {name:'Very unhealthy', color:'#bd83e8'};
  return {name:'Hazardous', color:'#a83c55'};
}

function updateThresholdIndicator(id, value, guideline, highLimit) {
  const status = document.getElementById(id + 'Status');
  const valueEl = document.getElementById(id + 'ThresholdValue');
  valueEl.textContent = Number(value).toLocaleString();
  status.className = 'thresholdstatus';
  if (value <= guideline) {
    status.textContent = 'Normal';
    status.classList.add('normal');
  } else if (value <= highLimit) {
    status.textContent = 'Warning';
    status.classList.add('warning');
  } else {
    status.textContent = 'High';
    status.classList.add('high');
  }
}

function drawChart() {
  const canvas = document.getElementById('chart');
  const rect = canvas.getBoundingClientRect();
  if (!rect.width || !rect.height) return;
  const dpr = window.devicePixelRatio || 1;
  canvas.width = Math.round(rect.width * dpr);
  canvas.height = Math.round(rect.height * dpr);
  const ctx = canvas.getContext('2d');
  ctx.setTransform(dpr,0,0,dpr,0,0);
  const w = rect.width, h = rect.height;
  const left = 38, right = 12, top = 15, bottom = 25;
  ctx.clearRect(0,0,w,h);
  ctx.font = '10px system-ui';
  ctx.fillStyle = '#819198';
  if (history.length < 2) {
    ctx.fillText('Collecting measurements…', left, h/2);
    return;
  }
  const maxVal = Math.max(20, ...history.flatMap(p => [p.pm1,p.pm25,p.pm10])) * 1.15;
  for (let i=0;i<=4;i++) {
    const y = top + (h-top-bottom)*i/4;
    ctx.strokeStyle = '#eaf0f1'; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(left,y); ctx.lineTo(w-right,y); ctx.stroke();
    ctx.fillStyle = '#819198';
    ctx.fillText(Math.round(maxVal*(1-i/4)), 3, y+3);
  }
  const keys = ['pm1','pm25','pm10'];
  keys.forEach(key => {
    ctx.beginPath();
    history.forEach((p,i) => {
      const x = left + (i/Math.max(1,MAX_POINTS-1))*(w-left-right);
      const y = h-bottom - (p[key]/maxVal)*(h-top-bottom);
      if (i===0) ctx.moveTo(x,y); else ctx.lineTo(x,y);
    });
    ctx.strokeStyle = COLORS[key]; ctx.lineWidth = 2.3;
    ctx.lineJoin = 'round'; ctx.lineCap = 'round'; ctx.stroke();
  });
  ctx.fillStyle = '#819198';
  ctx.fillText('Earlier', left, h-5);
  ctx.fillText('Latest', w-42, h-5);
}

function setText(id,value) {
  document.getElementById(id).textContent = value;
}

async function tick() {
  try {
    const response = await fetch('/data', {cache:'no-store'});
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const d = await response.json();
    if (!d.valid) {
      document.getElementById('notice').style.display = 'block';
      setText('sensorStatus','Not responding');
      document.getElementById('sensorStatus').className = 'sysvalue bad';
      setText('webStatus','Connected');
      document.getElementById('webStatus').className = 'sysvalue good';
      setText('connectionText','SENSOR ISSUE');
      document.getElementById('connectionDot').className = 'dot';
      return;
    }

    document.getElementById('notice').style.display = 'none';
    ['pm1','pm25','pm10','n03','n05','n10','n25','n50','n100'].forEach(k => setText(k, Number(d[k]).toLocaleString()));
    setText('pm25small', Number(d.pm25).toLocaleString());
    updateThresholdIndicator('pm25', Number(d.pm25), 15, 35);
    updateThresholdIndicator('pm10', Number(d.pm10), 45, 100);

    const level = airLevel(Number(d.pm25));
    setText('quality',level.name);
    document.getElementById('qualityDot').style.background = level.color;

    history.push({pm1:Number(d.pm1),pm25:Number(d.pm25),pm10:Number(d.pm10)});
    if (history.length > MAX_POINTS) history.shift();
    drawChart();
    saveMeasurement(d);

    const now = new Date();
    setText('lastUpdate',now.toLocaleTimeString());
    setText('uptime',Math.floor(d.uptime/3600)+' h '+Math.floor((d.uptime%3600)/60)+' min');
    setText('errors',Number(d.errors).toLocaleString());

    setText('connectionText','SYSTEM ONLINE');
    document.getElementById('connectionDot').className = 'dot online';
    setText('webStatus','Connected');
    document.getElementById('webStatus').className = 'sysvalue good';
    setText('sensorStatus','Detected · 0x40');
    document.getElementById('sensorStatus').className = 'sysvalue good';
  } catch(e) {
    setText('connectionText','CONNECTION LOST');
    document.getElementById('connectionDot').className = 'dot';
    setText('webStatus','Disconnected');
    document.getElementById('webStatus').className = 'sysvalue bad';
  }
}
tick();
setInterval(tick,2000);
window.addEventListener('resize',drawChart);
</script>
</body>
</html>
)rawliteral";

// ---------------- Web handlers ----------------
void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleData() {
  char json[400];
  snprintf(json, sizeof(json),
    "{\"valid\":%s,\"age_ms\":%lu,\"uptime\":%lu,\"errors\":%lu,"
    "\"pm1\":%u,\"pm25\":%u,\"pm10\":%u,"
    "\"pm1_std\":%u,\"pm25_std\":%u,\"pm10_std\":%u,"
    "\"n03\":%u,\"n05\":%u,\"n10\":%u,\"n25\":%u,\"n50\":%u,\"n100\":%u}",
    reading.valid ? "true" : "false",
    reading.valid ? millis() - reading.timestamp : 0UL,
    millis() / 1000, errorCount,
    reading.pm1, reading.pm25, reading.pm10,
    reading.pm1_std, reading.pm25_std, reading.pm10_std,
    reading.n03, reading.n05, reading.n10, reading.n25, reading.n50, reading.n100);
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", json);
}

// ---------------- Setup / loop ----------------
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nAirWatch wireless monitor starting");

  Wire.begin();  // XIAO ESP32S3 default: SDA=D4, SCL=D5
  Wire.setClock(100000);
  delay(100);
  if (hm3301Init()) Serial.println("HM3301 found at 0x40");
  else Serial.println("HM3301 NOT found - check Grove cable and I2C connection");

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 30000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected! Open http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.printf("WiFi connection failed, status code %d\n", WiFi.status());
    Serial.println("Starting fallback hotspot 'AirQuality-ESP32' (password: airquality)");
    WiFi.mode(WIFI_AP);
    WiFi.softAP("AirQuality-ESP32", "airquality");
    Serial.print("Connect to the hotspot and open http://");
    Serial.println(WiFi.softAPIP());
  }

  if (MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("Also available at http://%s.local\n", HOSTNAME);
  }

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();
  Serial.println("AirWatch web server started");
}

void loop() {
  server.handleClient();

  static unsigned long lastRead = 0;
  if (millis() - lastRead >= READ_INTERVAL_MS) {
    lastRead = millis();
    if (hm3301Read(reading)) {
      Serial.printf("PM1.0=%u  PM2.5=%u  PM10=%u ug/m3\n",
                    reading.pm1, reading.pm25, reading.pm10);
    } else {
      errorCount++;
      Serial.println("HM3301 read failed");
      if (millis() - reading.timestamp > 10000) reading.valid = false;
      hm3301Init();
    }
  }

  static unsigned long lastWifiCheck = 0;
  if (WiFi.getMode() == WIFI_STA &&
      WiFi.status() != WL_CONNECTED &&
      millis() - lastWifiCheck > 10000) {
    lastWifiCheck = millis();
    WiFi.reconnect();
  }
}
