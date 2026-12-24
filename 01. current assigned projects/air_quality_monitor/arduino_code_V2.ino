#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Wire.h>
#include <Preferences.h>
#include <DNSServer.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>

// ---------- OPTIONAL DEFAULT NETWORK ----------
// Used only when no Wi-Fi credentials have been saved yet.
const char* WIFI_SSID     = "Fablab";
const char* WIFI_PASSWORD = "#JNWsf!@2025";
const char* HOSTNAME      = "airquality";
// ----------------------------------------------

// Setup hotspot shown when the saved room Wi-Fi is unavailable.
const char* SETUP_AP_NAME = "AirWatch-Setup";
const char* SETUP_AP_PASS = "airwatch123"; // at least 8 characters
const byte DNS_PORT = 53;
Preferences preferences;
DNSServer dnsServer;

// ThingsBoard Cloud MQTT over TLS. Configure token and CA certificate at /config.
const char* TB_HOST = "mqtt.thingsboard.cloud";
const uint16_t TB_PORT = 8883;
const char* TB_TELEMETRY_TOPIC = "v1/devices/me/telemetry";
WiFiClientSecure tbSecureClient;
PubSubClient tbMqtt(tbSecureClient);
String tbToken, tbCaPem;
bool tbTlsConfigured = false;
unsigned long lastMqttAttempt = 0;
unsigned long lastTelemetryPublish = 0;
unsigned long mqttPublishErrors = 0;
const unsigned long MQTT_RETRY_INTERVAL_MS = 10000;
const unsigned long TELEMETRY_INTERVAL_MS = 5000;
String savedSSID, savedPassword, roomLocation = "Location not set";
bool setupAPActive = false;
bool stationAttemptInProgress = false;
bool reconnectRequested = false;
unsigned long stationAttemptStarted = 0;
unsigned long lastWiFiAttempt = 0;
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 20000;
const unsigned long WIFI_RETRY_INTERVAL_MS = 15000;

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
@media(max-width:800px){.overview{grid-template-columns:1fr}.lower{grid-template-columns:1fr}.primary{min-height:220px}}
@media(max-width:560px){.topbar{padding:14px 16px}main{padding:0 14px 25px;margin:20px auto}.heading{align-items:flex-start;flex-direction:column}h1{font-size:21px}.updated{text-align:left}.metrics{gap:8px}.metric{padding:14px 11px;min-height:128px}.metricvalue{font-size:25px;margin-top:17px}.metricname{font-size:11px}.bigvalue{font-size:57px}.chartpanel,.tablepanel,.systempanel{padding:16px}.brandname{font-size:17px}}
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

  <section class="panel" style="padding:16px 19px;margin-bottom:18px;display:flex;justify-content:space-between;align-items:center;gap:14px;flex-wrap:wrap">
    <div><div class="syslabel" style="font-size:11px;text-transform:uppercase;letter-spacing:1px">Current monitoring location</div><strong id="roomLocation" style="display:block;font-size:18px;margin-top:5px">Loading location…</strong><div id="networkInfo" class="panelsub">Checking network…</div></div>
    <div style="display:flex;gap:8px;flex-wrap:wrap"><button onclick="editLocation()" style="border:0;border-radius:9px;padding:10px 13px;background:#dff6f0;color:#137d70;font-weight:700;cursor:pointer">Change location</button><a href="/config" style="text-decoration:none;border-radius:9px;padding:10px 13px;background:#173d4b;color:white;font-size:13px;font-weight:700">Wi-Fi setup</a></div>
  </section>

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
      <div class="systemrow"><span class="syslabel">ThingsBoard MQTT</span><span class="sysvalue" id="mqttStatus">Not configured</span></div>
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

function airLevel(v) {
  if (v <= 12) return {name:'Good', color:'#35d6a6'};
  if (v <= 35.4) return {name:'Moderate', color:'#f1c75b'};
  if (v <= 55.4) return {name:'Unhealthy for sensitive groups', color:'#f39a55'};
  if (v <= 150.4) return {name:'Unhealthy', color:'#ef6969'};
  if (v <= 250.4) return {name:'Very unhealthy', color:'#bd83e8'};
  return {name:'Hazardous', color:'#a83c55'};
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

async function editLocation() {
  const current = document.getElementById('roomLocation').textContent;
  const value = prompt('Enter this sensor location (for example: Room 204 or Printer Area):', current);
  if (value === null || !value.trim()) return;
  const body = new URLSearchParams({location:value.trim()});
  try {
    const r = await fetch('/setlocation', {method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
    if (!r.ok) throw new Error('Save failed');
    setText('roomLocation', value.trim());
  } catch(e) { alert('Could not save location. Connect to the AirWatch device and try again.'); }
}

async function tick() {
  try {
    const response = await fetch('/data', {cache:'no-store'});
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const d = await response.json();
    setText('roomLocation', d.location || 'Location not set');
    setText('networkInfo', d.ap ? 'Setup hotspot active · connect to AirWatch-Setup' : ('Wi-Fi: ' + (d.ssid || 'Connected') + ' · Device IP: ' + (d.ip || '')));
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

    const level = airLevel(Number(d.pm25));
    setText('quality',level.name);
    document.getElementById('qualityDot').style.background = level.color;

    history.push({pm1:Number(d.pm1),pm25:Number(d.pm25),pm10:Number(d.pm10)});
    if (history.length > MAX_POINTS) history.shift();
    drawChart();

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
    setText('mqttStatus', d.mqtt ? 'Connected' : 'Disconnected');
    document.getElementById('mqttStatus').className = d.mqtt ? 'sysvalue good' : 'sysvalue bad';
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

// ---------------- Wi-Fi, location and web handlers ----------------
String jsonEscape(const String& input) {
  String out;
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if ((uint8_t)c >= 32) out += c;
  }
  return out;
}

void startSetupAP() {
  if (setupAPActive) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SETUP_AP_NAME, SETUP_AP_PASS);
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());
  setupAPActive = true;
  Serial.println("\nWi-Fi setup hotspot started");
  Serial.printf("Connect to %s (password: %s), then open http://192.168.4.1\n", SETUP_AP_NAME, SETUP_AP_PASS);
}

void stopSetupAP() {
  if (!setupAPActive) return;
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  setupAPActive = false;
  Serial.println("Setup hotspot stopped; normal Wi-Fi connected.");
}

void beginStationConnection() {
  if (savedSSID.isEmpty() || savedSSID == "YOUR_WIFI_NAME") {
    stationAttemptInProgress = false;
    startSetupAP();
    return;
  }

  // Keep the setup hotspot running while the station joins the room network.
  // Do not repeatedly call WiFi.begin() while the driver is still connecting.
  WiFi.mode(WIFI_AP_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(savedSSID.c_str(), savedPassword.c_str());
  stationAttemptStarted = millis();
  lastWiFiAttempt = stationAttemptStarted;
  stationAttemptInProgress = true;
  Serial.printf("Connecting to Wi-Fi: %s\n", savedSSID.c_str());
}

void handleRoot() { server.send_P(200, "text/html", INDEX_HTML); }

void handleConfig() {
  String page = R"HTML(<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><title>AirWatch Wi-Fi setup</title><style>body{font-family:Arial;background:#f2f6f7;margin:0;padding:22px;color:#18313b}.box{max-width:440px;margin:35px auto;background:white;padding:25px;border-radius:16px;box-shadow:0 8px 25px #0001}input{width:100%;box-sizing:border-box;padding:12px;margin:7px 0 15px;border:1px solid #ccd8dc;border-radius:8px}button{width:100%;padding:13px;background:#137f75;color:white;border:0;border-radius:8px;font-weight:bold}small{color:#667}a{color:#137f75}</style></head><body><div class="box"><h2>AirWatch connection setup</h2><p>Enter the Wi-Fi details for this room. The device will save them and reconnect automatically.</p><form method="POST" action="/savewifi"><label>Wi-Fi network name (SSID)</label><input name="ssid" required maxlength="32" value=")HTML";
  page += savedSSID;
  page += R"HTML("><label>Wi-Fi password</label><input name="password" type="password" maxlength="64" placeholder="Enter Wi-Fi password"><label>Room / installation location</label><input name="location" maxlength="60" value=")HTML";
  page += roomLocation;
  page += R"HTML("><label>ThingsBoard device access token</label><input name="tbtoken" maxlength="256" placeholder="Paste AirWatch-XIAO access token"><label>ThingsBoard TLS root CA certificate (PEM)</label><textarea name="tbca" rows="7" style="width:100%;box-sizing:border-box;padding:10px;border:1px solid #ccd8dc;border-radius:8px;font-family:monospace" placeholder="-----BEGIN CERTIFICATE-----&#10;Paste the CA certificate supplied by ThingsBoard here&#10;-----END CERTIFICATE-----"></textarea><small>Leave these two fields blank to keep previously saved ThingsBoard settings. MQTT uses TLS certificate verification.</small><button type="submit">Save and connect</button></form><p><small>After connecting, join the same Wi-Fi network on your phone/computer and open the device IP shown in the serial monitor or router.</small></p><p><a href="/">Back to dashboard</a></p></div></body></html>)HTML";
  server.send(200, "text/html", page);
}

void handleSaveWiFi() {
  String ssid = server.arg("ssid");
  String password = server.arg("password");
  String location = server.arg("location");
  ssid.trim(); location.trim();
  if (ssid.isEmpty()) { server.send(400, "text/plain", "SSID is required"); return; }
  preferences.putString("ssid", ssid);
  // Empty password field keeps the existing saved password for the same network.
  if (!password.isEmpty()) preferences.putString("password", password);
  if (!location.isEmpty()) { roomLocation = location; preferences.putString("location", roomLocation); }
  String newToken = server.arg("tbtoken"); newToken.trim();
  String newCa = server.arg("tbca"); newCa.trim();
  if (!newToken.isEmpty()) { tbToken = newToken; preferences.putString("tbtoken", tbToken); }
  if (!newCa.isEmpty()) { tbCaPem = newCa; preferences.putString("tbca", tbCaPem); }
  savedSSID = ssid;
  if (!password.isEmpty()) savedPassword = password;
  server.send(200, "text/html", "<html><meta name='viewport' content='width=device-width,initial-scale=1'><body style='font-family:Arial;padding:25px'><h2>Wi-Fi details saved</h2><p>AirWatch will now reconnect. Keep the setup hotspot available until the new Wi-Fi connection succeeds.</p><p>You can close this page.</p></body></html>");
  // Defer the Wi-Fi driver change until after this HTTP response is sent.
  reconnectRequested = true;
}

void handleSetLocation() {
  String location = server.arg("location");
  location.trim();
  if (location.isEmpty() || location.length() > 60) { server.send(400, "text/plain", "Invalid location"); return; }
  roomLocation = location;
  preferences.putString("location", roomLocation);
  server.send(200, "text/plain", "Location saved");
}

void handleData() {
  String json = "{\"valid\":" + String(reading.valid ? "true" : "false") +
    ",\"age_ms\":" + String(reading.valid ? millis() - reading.timestamp : 0UL) +
    ",\"uptime\":" + String(millis() / 1000) + ",\"errors\":" + String(errorCount) +
    ",\"pm1\":" + String(reading.pm1) + ",\"pm25\":" + String(reading.pm25) + ",\"pm10\":" + String(reading.pm10) +
    ",\"pm1_std\":" + String(reading.pm1_std) + ",\"pm25_std\":" + String(reading.pm25_std) + ",\"pm10_std\":" + String(reading.pm10_std) +
    ",\"n03\":" + String(reading.n03) + ",\"n05\":" + String(reading.n05) + ",\"n10\":" + String(reading.n10) +
    ",\"n25\":" + String(reading.n25) + ",\"n50\":" + String(reading.n50) + ",\"n100\":" + String(reading.n100) +
    ",\"location\":\"" + jsonEscape(roomLocation) + "\",\"ssid\":\"" + jsonEscape(WiFi.status() == WL_CONNECTED ? WiFi.SSID() : savedSSID) +
    "\",\"ip\":\"" + (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : WiFi.softAPIP().toString()) +
    "\",\"ap\":" + String(setupAPActive ? "true" : "false") + ",\"mqtt\":" + String(tbMqtt.connected() ? "true" : "false") + "}";
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", json);
}

// ---------------- ThingsBoard MQTT ----------------
// Re-apply token/CA after they are saved from the setup page. Without this,
// the CA is only loaded in setup(), so a first-time configuration would not
// work until the device was rebooted (and the client may hold a stale pointer
// to the old tbCaPem buffer after it is reassigned).
void applyThingsBoardConfig() {
  tbMqtt.disconnect();
  tbSecureClient.stop();
  if (!tbCaPem.isEmpty()) {
    tbSecureClient.setCACert(tbCaPem.c_str());
    tbTlsConfigured = true;
  }
  lastMqttAttempt = 0;  // try to connect as soon as Wi-Fi is up
}

void maintainThingsBoard() {
  if (WiFi.status() != WL_CONNECTED || tbToken.isEmpty() || !tbTlsConfigured) return;

  if (!tbMqtt.connected() && millis() - lastMqttAttempt >= MQTT_RETRY_INTERVAL_MS) {
    lastMqttAttempt = millis();
    String clientId = "AirWatch-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    Serial.print("Connecting to ThingsBoard MQTT... ");
    if (tbMqtt.connect(clientId.c_str(), tbToken.c_str(), nullptr)) {
      Serial.println("connected");
    } else {
      Serial.printf("failed, state=%d\n", tbMqtt.state());
    }
  }

  if (tbMqtt.connected()) tbMqtt.loop();

  if (tbMqtt.connected() && reading.valid &&
      millis() - lastTelemetryPublish >= TELEMETRY_INTERVAL_MS) {
    lastTelemetryPublish = millis();
    String payload = "{\"PM1\":" + String(reading.pm1) +
      ",\"PM2_5\":" + String(reading.pm25) +
      ",\"PM10\":" + String(reading.pm10) +
      ",\"location\":\"" + jsonEscape(roomLocation) + "\"}";
    if (tbMqtt.publish(TB_TELEMETRY_TOPIC, payload.c_str())) {
      Serial.println("ThingsBoard telemetry published");
    } else {
      mqttPublishErrors++;
      Serial.println("ThingsBoard telemetry publish failed");
    }
  }
}

// ---------------- Setup / loop ----------------
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nAirWatch wireless monitor starting");

  preferences.begin("airwatch", false);
  savedSSID = preferences.getString("ssid", WIFI_SSID);
  savedPassword = preferences.getString("password", WIFI_PASSWORD);
  roomLocation = preferences.getString("location", "Location not set");
  tbToken = preferences.getString("tbtoken", "");
  tbCaPem = preferences.getString("tbca", "");

  Wire.begin();  // XIAO ESP32S3 default: SDA=D4, SCL=D5
  Wire.setClock(100000);
  delay(100);
  if (hm3301Init()) Serial.println("HM3301 found at 0x40");
  else Serial.println("HM3301 NOT found - check Grove cable and I2C connection");

  tbMqtt.setServer(TB_HOST, TB_PORT);
  tbMqtt.setKeepAlive(30);
  tbMqtt.setSocketTimeout(5);
  tbMqtt.setBufferSize(768);
  if (!tbCaPem.isEmpty()) {
    tbSecureClient.setCACert(tbCaPem.c_str());
    tbTlsConfigured = true;
    Serial.println("ThingsBoard TLS CA certificate loaded");
  } else {
    Serial.println("ThingsBoard not configured: add device token and CA PEM at /config");
  }

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false); // retries are managed below, without overlapping attempts
  startSetupAP();               // always make setup access available during connection
  beginStationConnection();     // non-blocking connection attempt


  server.on("/", HTTP_GET, handleRoot);
  server.on("/data", HTTP_GET, handleData);
  server.on("/config", HTTP_GET, handleConfig);
  server.on("/savewifi", HTTP_POST, handleSaveWiFi);
  server.on("/setlocation", HTTP_POST, handleSetLocation);
  server.onNotFound([]() {
    if (setupAPActive) handleConfig();
    else server.send(404, "text/plain", "Not found");
  });
  server.begin();
  Serial.println("AirWatch web server started");
}

void loop() {
  server.handleClient();
  maintainThingsBoard();
  if (setupAPActive) dnsServer.processNextRequest();

  static unsigned long lastRead = 0;
  if (millis() - lastRead >= READ_INTERVAL_MS) {
    lastRead = millis();
    if (hm3301Read(reading)) {
      Serial.printf("PM1.0=%u  PM2.5=%u  PM10=%u ug/m3\n", reading.pm1, reading.pm25, reading.pm10);
    } else {
      errorCount++;
      Serial.println("HM3301 read failed");
      if (millis() - reading.timestamp > 10000) reading.valid = false;
      hm3301Init();
    }
  }

  // If the device moves out of range of its saved room network, keep the
  // dashboard reachable through the setup hotspot while retrying Wi-Fi.
  // Apply credentials submitted on the setup page only after the response is sent.
  if (reconnectRequested) {
    reconnectRequested = false;
    applyThingsBoardConfig();
    stationAttemptInProgress = false;
    WiFi.disconnect(false, false); // stop old station attempt; preserve AP
    delay(150);
    beginStationConnection();
  }

  const bool connected = (WiFi.status() == WL_CONNECTED);
  if (connected) {
    if (stationAttemptInProgress) {
      Serial.printf("Connected to %s. Dashboard: http://%s/\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      stationAttemptInProgress = false;
      if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
    }
    // Once connected, turn off the temporary setup hotspot.
    if (setupAPActive) stopSetupAP();
  } else if (stationAttemptInProgress && millis() - stationAttemptStarted >= WIFI_CONNECT_TIMEOUT_MS) {
    Serial.println("Wi-Fi connection timed out. AirWatch-Setup remains available.");
    WiFi.disconnect(false, false); // cancel the stale attempt
    stationAttemptInProgress = false;
    lastWiFiAttempt = millis();
    if (!setupAPActive) startSetupAP();
  } else if (!stationAttemptInProgress && !savedSSID.isEmpty() &&
             millis() - lastWiFiAttempt >= WIFI_RETRY_INTERVAL_MS) {
    if (!setupAPActive) startSetupAP();
    Serial.println("Retrying saved Wi-Fi; setup hotspot remains available.");
    beginStationConnection();
  }
}
