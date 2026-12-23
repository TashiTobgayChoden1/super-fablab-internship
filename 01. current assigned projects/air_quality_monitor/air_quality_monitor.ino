/*
  XIAO ESP32S3 + Grove HM3301 laser PM sensor  ->  WiFi  ->  ThingsBoard (MQTT)
  Sends only air-quality telemetry: PM1, PM2_5, PM10 (ug/m3).

  Wiring (Grove I2C port): SDA -> D4, SCL -> D5

  Libraries (Library Manager): PubSubClient by Nick O'Leary
  Board: "XIAO_ESP32S3" (esp32 by Espressif), USB CDC On Boot: Enabled

  Set USE_DUMMY_DATA to true to test WiFi + ThingsBoard without the sensor.
*/

#include <WiFi.h>
#include <Wire.h>
#include <PubSubClient.h>

// ======================= SETTINGS (change these) =======================
const char* WIFI_SSID     = "Fablab";        // 2.4 GHz network only
const char* WIFI_PASSWORD = "#JNWsf!@2025";

const char* TB_HOST  = "mqtt.thingsboard.cloud";     // EU: mqtt.eu.thingsboard.cloud
const int   TB_PORT  = 1883;                         // plain MQTT
const char* TB_TOKEN = "ncib695vv1h2x901nybb";

const unsigned long SEND_INTERVAL_MS = 10000;        // send every 10 seconds
const bool USE_DUMMY_DATA = false;                   // true = random test values
// =======================================================================

const char* TELEMETRY_TOPIC = "v1/devices/me/telemetry";  // do not change

WiFiClient   wifiClient;
PubSubClient mqtt(wifiClient);
unsigned long lastSend = 0;
unsigned long lastMqttAttempt = 0;

// ---------------- Sensor (HM3301) ----------------
const uint8_t HM3301_ADDR       = 0x40;
const uint8_t HM3301_SELECT_I2C = 0x88;

struct AirData {
  uint16_t pm1;    // ug/m3
  uint16_t pm25;   // ug/m3
  uint16_t pm10;   // ug/m3
  bool     ok;
};

bool hm3301Init() {
  Wire.beginTransmission(HM3301_ADDR);
  Wire.write(HM3301_SELECT_I2C);
  return Wire.endTransmission() == 0;
}

void setupSensor() {
  if (USE_DUMMY_DATA) return;
  Wire.begin();            // XIAO ESP32S3 default: SDA=D4, SCL=D5
  Wire.setClock(100000);
  delay(100);
  if (hm3301Init()) Serial.println("HM3301 found at 0x40");
  else Serial.println("HM3301 NOT found - check Grove cable and I2C connection");
}

AirData readSensor() {
  AirData d = {0, 0, 0, false};

  if (USE_DUMMY_DATA) {
    d.pm1  = random(10, 300) / 10;
    d.pm25 = random(50, 600) / 10;
    d.pm10 = random(100, 900) / 10;
    d.ok = true;
    return d;
  }

  uint8_t buf[29];
  if (Wire.requestFrom(HM3301_ADDR, (uint8_t)29) != 29) {
    hm3301Init();
    return d;
  }
  for (int i = 0; i < 29; i++) buf[i] = Wire.read();

  uint8_t sum = 0;
  for (int i = 0; i < 28; i++) sum += buf[i];
  if (sum != buf[28]) return d;                 // checksum failed

  auto u16 = [&](int i) { return (uint16_t)((buf[i] << 8) | buf[i + 1]); };
  d.pm1  = u16(10);   // atmospheric values
  d.pm25 = u16(12);
  d.pm10 = u16(14);
  d.ok = true;
  return d;
}

// ---------------- WiFi ----------------
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.printf("Connecting to WiFi \"%s\"", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi OK  IP: %s  Signal: %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    Serial.printf("\nWiFi FAILED (status %d) - will retry\n", WiFi.status());
  }
}

// ---------------- ThingsBoard (MQTT) ----------------
void connectThingsBoard() {
  if (mqtt.connected()) return;

  Serial.printf("Connecting to ThingsBoard %s:%d ... ", TB_HOST, TB_PORT);
  String clientId = "xiao-s3-" + String((uint32_t)ESP.getEfuseMac(), HEX);

  // ThingsBoard rule: username = access token, password = empty
  if (mqtt.connect(clientId.c_str(), TB_TOKEN, NULL)) {
    Serial.println("connected");
  } else {
    Serial.printf("failed, rc=%d\n", mqtt.state());
  }
}

void sendTelemetry() {
  AirData d = readSensor();
  if (!d.ok) {
    Serial.println("Sensor reading invalid - skipped");
    return;
  }

  // JSON: {"PM1":5,"PM2_5":12,"PM10":20}
  char payload[96];
  snprintf(payload, sizeof(payload),
           "{\"PM1\":%u,\"PM2_5\":%u,\"PM10\":%u}",
           d.pm1, d.pm25, d.pm10);

  bool sent = mqtt.publish(TELEMETRY_TOPIC, payload);
  Serial.printf("Publish %s: %s\n", sent ? "OK" : "FAILED", payload);
}

// ---------------- Arduino setup / loop ----------------
void setup() {
  Serial.begin(115200);
  delay(2000);                    // time to open the Serial Monitor
  Serial.println("\n=== XIAO ESP32S3 Air Quality -> ThingsBoard ===");

  setupSensor();
  connectWiFi();

  mqtt.setServer(TB_HOST, TB_PORT);
  mqtt.setBufferSize(256);
}

void loop() {
  // 1) Keep WiFi alive
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
    return;
  }

  // 2) Keep MQTT alive (retry every 5 s, without blocking the loop)
  if (!mqtt.connected()) {
    if (millis() - lastMqttAttempt >= 5000) {
      lastMqttAttempt = millis();
      connectThingsBoard();
    }
    return;
  }
  mqtt.loop();

  // 3) Send data on a timer
  if (millis() - lastSend >= SEND_INTERVAL_MS) {
    lastSend = millis();
    sendTelemetry();
  }
}
