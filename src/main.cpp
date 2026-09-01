#include <Arduino.h>

// One source, two chips. The ESP8266 and ESP32 cores expose the same features
// under different header and class names, so everything platform-specific is
// funnelled through the aliases below and the rest of the file never has to
// care which board it is building for.
#if defined(ESP32)
  #include <WiFi.h>
  #include <WiFiClientSecure.h>
  #include <HTTPClient.h>
  #include <HTTPUpdate.h>
  #include <WebServer.h>
  #include <Update.h>
  #define WebServerClass WebServer
  #define HttpUpdater    httpUpdate
#else
  #include <ESP8266WiFi.h>
  #include <WiFiClientSecure.h>
  #include <ESP8266HTTPClient.h>
  #include <ESP8266httpUpdate.h>
  #include <ESP8266WebServer.h>
  #define WebServerClass ESP8266WebServer
  #define HttpUpdater    ESPhttpUpdate
#endif

// ArduinoOTA (the espota push path) costs flash the ESP8266 cannot spare: an
// 8266 can only take an over-the-air image that fits in the space left beside
// the running one, so every kilobyte here decides whether the node can be
// updated remotely at all. It is switched off there and left on for the ESP32,
// which has separate OTA partitions and room to spare. Web upload and the HTTP
// pull still work on both.
#ifndef ENABLE_ARDUINO_OTA
  #define ENABLE_ARDUINO_OTA 1
#endif
#if ENABLE_ARDUINO_OTA
  #include <ArduinoOTA.h>
#endif

#include <LittleFS.h>
#include <PubSubClient.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFiManager.h>

/**
 * Sisaket Hospital IoT Firmware v7.3.5 — HiveMQ Cloud Edition
 * Lightweight Cold Chain Sensor Node
 *
 * - WiFiManager for zero-touch WiFi provisioning
 * - HiveMQ Cloud (TLS 8883) for real-time MQTT
 * - Google Sheets (HTTPS) for long-term database logging
 * - ArduinoOTA for wireless firmware updates
 * - HTTP OTA: auto-check for firmware updates
 * - Web Config: http://<device-ip>/ for settings
 * - Topics: factory/{zone}/temp/{device_name}    {"t","ip","rssi","fw"} every 10s
 *           factory/{zone}/status/{device_name}  retained "online"/"offline" (LWT)
 *           factory/{zone}/ip/{device_name}      announcement from the web UI
 */

// --- PROTOTYPES ---
void reconnect();
void sendToGoogleSheets(float temp);
void setupOTA();
void checkHttpOTA();
int scanSensorPin();
float readCalibratedTemp();
void initSensor(int pin);
void loadConfig();
void saveConfig();
void setupWebServer();
void handleRoot();
void handleSave();
void handleReboot();
void handleApi();
void handleScan();
void handleUpdate();
void handleUploadDone();
void handleUploadData();
void handleSendIP();
bool requireAuth();

// --- CONFIGURABLE SETTINGS (saved to LittleFS) ---
char cfg_mqtt_server[80] = "4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud";
char cfg_mqtt_port[6]    = "8883";
char cfg_mqtt_user[40]   = "admin";
char cfg_mqtt_pass[40]   = "Admin10700";
char cfg_device_name[40] = "MED-FRIDGE-01";
char cfg_device_zone[20] = "zone-A";
char cfg_sheets_id[80]   = "AKfycbywcMpt8qnaSsNrstUir05ZpFrSK7UHMLBwg9qUz8mfwH9S-tYfGoDtPCDLhujPfAGeSQ";
char cfg_temp_offset[10] = "0.0";   // °C added to every reading (probe calibration)
char cfg_ota_url[120]    = "http://14.11.0.85/Drug/AutoPrint/IOT/firmware.bin";

// --- TIMING CONFIG ---
const unsigned long MQTT_INTERVAL   = 10000;    // 10 seconds — Dashboard real-time
const unsigned long SHEETS_INTERVAL = 1800000;  // 30 minutes — Google Sheets database
// The update server decides whether a check installs anything: it must answer
// 304 when x-ESP8266-version matches. A server that answers 200 to everything
// turns every check into a reflash-and-reboot, so the cadence is deliberately
// slow and never runs at boot — a node caught in that loop still spends ten
// minutes reporting temperatures between attempts instead of none at all.
const unsigned long OTA_CHECK_INTERVAL   = 21600000; // 6 hours — HTTP OTA check
const unsigned long OTA_FIRST_CHECK_DELAY = 600000;  // 10 minutes of uptime first

// --- HTTP OTA CONFIG ---
// The .bin URL itself lives in cfg_ota_url so it can be changed from the web UI.
const char* OTA_HTTP_USER = "2";
const char* OTA_HTTP_PASS = "2";
const char* FW_VERSION = "7.3.5";

// --- CONFIG PORTAL (WiFiManager) ---
// The portal answers on http://192.168.4.1 to anyone in radio range. With this
// empty the access point is OPEN; set 8+ characters and the same value on every
// node, then print it on the deployment sheet. WPA2 is the only thing standing
// between a passerby and the WiFi settings of a vaccine fridge.
const char* PORTAL_AP_PASSWORD = "admin123";

// Injected after WiFiManager's own stylesheet, so these rules win. Same visual
// language as the device's config page: slate ground, cyan-to-blue accent.
const char PORTAL_CSS[] PROGMEM =
  "<style>"
  "body{background:#0f172a;color:#f8fafc;font-family:system-ui,sans-serif;padding:18px 12px}"
  ".wrap{max-width:420px;min-width:0;width:100%;text-align:left}"
  "h1{font-size:1.35rem;font-weight:700;background:linear-gradient(135deg,#22d3ee,#3b82f6);"
  "-webkit-background-clip:text;-webkit-text-fill-color:transparent;margin:4px 0 2px}"
  "h3{font-size:.78rem;font-weight:500;color:#64748b;margin:0 0 18px}"
  "label{display:block;font-size:.65rem;font-weight:600;color:#64748b;"
  "text-transform:uppercase;letter-spacing:.05em;margin:12px 0 4px}"
  "input{background:#0f172a;border:1px solid #334155;border-radius:10px;color:#f1f5f9;"
  "padding:10px;font-size:.9rem;width:100%;box-sizing:border-box}"
  "input:focus{border-color:#22d3ee;outline:none}"
  "button{background:linear-gradient(135deg,#22d3ee,#06b6d4);color:#0f172a;border:0;"
  "border-radius:12px;padding:12px;font-size:.85rem;font-weight:700;line-height:1.4;"
  "cursor:pointer;width:100%}"
  "button.D{background:#1e293b;color:#f87171;border:1px solid #7f1d1d}"
  "a{color:#22d3ee;font-weight:600;text-decoration:none}"
  "a:hover{color:#67e8f9;text-decoration:underline}"
  "hr{border:0;border-top:1px solid rgba(255,255,255,.08);margin:18px 0}"
  ".msg{background:rgba(30,41,59,.7);border:1px solid rgba(255,255,255,.08);"
  "border-left:4px solid #22d3ee;border-radius:12px;padding:14px;color:#cbd5e1;font-size:.85rem}"
  ".q{filter:invert(1) opacity(.55)}"
  "</style>";

// --- WEB CONFIG LOGIN ---
// Everything the config page can do — rewrite the broker, reboot, pull new
// firmware — was reachable by anyone on the hospital LAN. These are the same
// credentials the backend already sends when it proxies /api/scan, so change
// them here and in server/app/main.py together.
const char* WEB_USER = "admin";
const char* WEB_PASS = "admin";

// --- GOOGLE SHEETS INGEST KEY ---
// Leave empty to keep posting without a key. To close the /exec GET endpoint:
// flash every node with the same value here, then set the matching
// GET_INGEST_KEY script property in the Apps Script project.
const char* SHEETS_INGEST_KEY = "";

// --- HARDWARE SETUP ---
// Pin mapping: D1=5, D2=4, D3=0, D4=2, D5=14, D6=12, D7=13
#if defined(ESP32)
// Strapping and flash pins are left out: probing them can hold the chip in a
// boot mode or corrupt the SPI bus.
const int SCAN_PINS[] = {4, 5, 13, 14, 16, 17, 18};
const char* SCAN_LABELS[] = {"G4", "G5", "G13", "G14", "G16", "G17", "G18"};
const int SCAN_COUNT = 7;
#else
const int SCAN_PINS[] = {5, 4, 0, 2, 14, 12, 13};
const char* SCAN_LABELS[] = {"D1", "D2", "D3", "D4", "D5", "D6", "D7"};
const int SCAN_COUNT = 7;
#endif

OneWire* oneWire = nullptr;
DallasTemperature* sensors = nullptr;
int activeSensorPin = -1;
float lastTemp = -127.0;      // calibrated — this is what gets published
float lastTempRaw = -127.0;   // straight off the probe, shown for calibration
float tempOffset = 0.0;
bool sensorOk = false;

// --- NETWORK ---
WiFiClientSecure espClient;
PubSubClient mqttClient(espClient);
WebServerClass webServer(80);

char topic[80];
char statusTopic[80];
char clientId[30];
unsigned long lastMqttMsg = 0;
unsigned long lastSheetsMsg = 0;
unsigned long lastOtaCheck = 0;

int scanSensorPin() {
  Serial.println("Scanning D1-D7 for DS18B20 sensor...");
  for (int i = 0; i < SCAN_COUNT; i++) {
    OneWire ow(SCAN_PINS[i]);
    DallasTemperature ds(&ow);
    ds.begin();
    if (ds.getDeviceCount() > 0) {
      Serial.printf("  Found sensor on %s (GPIO%d)\n", SCAN_LABELS[i], SCAN_PINS[i]);
      return SCAN_PINS[i];
    }
  }
  Serial.println("  No sensor found! Defaulting to D2 (GPIO4)");
  return 4;
}

/**
 * Reads the probe and applies the calibration offset. Returns NAN when the
 * sensor does not answer, so callers never have to know the DS18B20 sentinel.
 */
float readCalibratedTemp() {
  sensors->requestTemperatures();
  float raw = sensors->getTempCByIndex(0);

  // 85.00 is the DS18B20 power-on reset value, not a reading: it appears when
  // the conversion never completed (bad wiring, brown-out, parasite power). It
  // reached the sheet often enough to wreck whole days of averages, so treat it
  // as a failed read and let the next cycle try again. Anything outside the
  // probe's own range is rejected the same way.
  bool bogus = (raw == DEVICE_DISCONNECTED_C) ||
               (fabs(raw - 85.0) < 0.01) ||
               (raw < -55.0) || (raw > 80.0);
  sensorOk = !bogus;
  if (bogus) {
    Serial.printf("Sensor read rejected: %.2f\n", raw);
    return NAN;
  }
  lastTempRaw = raw;
  lastTemp = raw + tempOffset;
  return lastTemp;
}

void initSensor(int pin) {
  if (sensors) { delete sensors; sensors = nullptr; }
  if (oneWire) { delete oneWire; oneWire = nullptr; }
  oneWire = new OneWire(pin);
  sensors = new DallasTemperature(oneWire);
  sensors->begin();
  activeSensorPin = pin;
}

// --- CONFIG PERSISTENCE (LittleFS) ---
void loadConfig() {
  if (!LittleFS.exists("/config.txt")) return;
  File f = LittleFS.open("/config.txt", "r");
  if (!f) return;
  auto readLine = [&](char* buf, size_t sz) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() > 0) strncpy(buf, line.c_str(), sz - 1);
  };
  readLine(cfg_mqtt_server, sizeof(cfg_mqtt_server));
  readLine(cfg_mqtt_port, sizeof(cfg_mqtt_port));
  readLine(cfg_mqtt_user, sizeof(cfg_mqtt_user));
  readLine(cfg_mqtt_pass, sizeof(cfg_mqtt_pass));
  readLine(cfg_device_name, sizeof(cfg_device_name));
  readLine(cfg_device_zone, sizeof(cfg_device_zone));
  readLine(cfg_sheets_id, sizeof(cfg_sheets_id));
  readLine(cfg_temp_offset, sizeof(cfg_temp_offset));  // absent in pre-7.2 files
  readLine(cfg_ota_url, sizeof(cfg_ota_url));          // absent in pre-7.2 files
  f.close();
  Serial.println("Config loaded from LittleFS");
}

void saveConfig() {
  File f = LittleFS.open("/config.txt", "w");
  if (!f) { Serial.println("Failed to save config!"); return; }
  f.println(cfg_mqtt_server);
  f.println(cfg_mqtt_port);
  f.println(cfg_mqtt_user);
  f.println(cfg_mqtt_pass);
  f.println(cfg_device_name);
  f.println(cfg_device_zone);
  f.println(cfg_sheets_id);
  f.println(cfg_temp_offset);
  f.println(cfg_ota_url);
  f.close();
  Serial.println("Config saved to LittleFS");
}

void applyConfig() {
  snprintf(topic, sizeof(topic), "factory/%s/temp/%s", cfg_device_zone, cfg_device_name);
  snprintf(statusTopic, sizeof(statusTopic), "factory/%s/status/%s", cfg_device_zone, cfg_device_name);
  tempOffset = atof(cfg_temp_offset);
  if (tempOffset < -20.0 || tempOffset > 20.0) tempOffset = 0.0;  // typo guard
  espClient.setInsecure();
  int port = atoi(cfg_mqtt_port);
  if (port <= 0 || port > 65535) port = 8883;
  mqttClient.setServer(cfg_mqtt_server, port);
  mqttClient.setKeepAlive(60);
}

// --- WEB CONFIG SERVER ---
String htmlEscape(const String& s) {
  String o; o.reserve(s.length() + 8);
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

/**
 * Guards every route that can read settings or change the device. Returns false
 * once it has already answered with a 401 challenge, so callers just bail out.
 * /api/status stays open: it is read-only and useful for plain monitoring.
 */
bool requireAuth() {
  if (webServer.authenticate(WEB_USER, WEB_PASS)) return true;
  webServer.requestAuthentication();
  return false;
}

void handleRoot() {
  if (!requireAuth()) return;
  float t = lastTemp;
  bool ok = sensorOk;
  String tempColor = ok ? ((t >= 2.0 && t <= 8.0) ? "#22d3ee" : "#ef4444") : "#ef4444";
  String pinLabel = "?";
  for (int i = 0; i < SCAN_COUNT; i++) {
    if (SCAN_PINS[i] == activeSensorPin) { pinLabel = SCAN_LABELS[i]; break; }
  }

  webServer.setContentLength(CONTENT_LENGTH_UNKNOWN);
  webServer.send(200, "text/html", "");
  webServer.sendContent(F(
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>ESP Config</title><style>"
    "*{box-sizing:border-box;margin:0;padding:0}"
    "body{font-family:system-ui,sans-serif;background:#0f172a;color:#f8fafc;padding:16px}"
    ".c{max-width:480px;margin:0 auto}"
    ".card{background:rgba(30,41,59,.7);border:1px solid rgba(255,255,255,.08);"
    "border-radius:16px;padding:20px;margin-bottom:12px}"
    ".h{font-size:1.2rem;font-weight:700;background:linear-gradient(135deg,#22d3ee,#3b82f6);"
    "-webkit-background-clip:text;-webkit-text-fill-color:transparent;margin-bottom:12px}"
    ".big{font-size:3rem;font-weight:300;text-align:center;margin:8px 0}"
    ".row{display:flex;justify-content:space-between;padding:4px 0;"
    "border-bottom:1px solid rgba(255,255,255,.04);font-size:.8rem}"
    ".row:last-child{border:none}.lbl{color:#64748b}.val{color:#cbd5e1;font-weight:600;font-family:monospace}"
    "label{display:block;font-size:.65rem;font-weight:600;color:#64748b;"
    "text-transform:uppercase;letter-spacing:.05em;margin:10px 0 4px}"
    "input,select{width:100%;padding:10px;background:#0f172a;border:1px solid #334155;"
    "border-radius:10px;color:#f1f5f9;font-size:.85rem;font-family:inherit}"
    "input:focus{border-color:#22d3ee;outline:none}"
    ".g2{display:grid;grid-template-columns:1fr 1fr;gap:10px}"
    ".btn{display:block;width:100%;padding:12px;border:none;border-radius:12px;"
    "font-size:.85rem;font-weight:700;cursor:pointer;text-align:center;margin-top:10px}"
    ".btn-s{background:linear-gradient(135deg,#22d3ee,#06b6d4);color:#0f172a}"
    ".btn-r{background:#1e293b;color:#f87171;border:1px solid #7f1d1d}"
    ".ok{color:#22c55e}.err{color:#ef4444}"
    "</style></head><body><div class='c'>"));

  // Status card
  webServer.sendContent(F("<div class='card'><div class='h'>"));
  webServer.sendContent(htmlEscape(cfg_device_name));
  webServer.sendContent(F("</div><div class='big' style='color:"));
  webServer.sendContent(tempColor);
  webServer.sendContent(F("'>"));
  if (ok) { webServer.sendContent(String(t, 1)); webServer.sendContent(F("&deg;C")); }
  else webServer.sendContent(F("---"));
  webServer.sendContent(F("</div><div class='row'><span class='lbl'>Zone</span><span class='val'>"));
  webServer.sendContent(htmlEscape(cfg_device_zone));
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>Raw / Offset</span><span class='val'>"));
  webServer.sendContent(ok ? (String(lastTempRaw, 2) + " &deg;C / " + (tempOffset >= 0 ? "+" : "") + String(tempOffset, 2))
                           : String("--- / ") + (tempOffset >= 0 ? "+" : "") + String(tempOffset, 2));
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>Sensor</span><span class='val'>"));
  webServer.sendContent(pinLabel + " (GPIO" + String(activeSensorPin) + ")");
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>MQTT</span><span class='val'>"));
  webServer.sendContent(mqttClient.connected() ? F("<span class='ok'>Connected</span>") : F("<span class='err'>Offline</span>"));
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>IP</span><span class='val'>"));
  webServer.sendContent(WiFi.localIP().toString());
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>RSSI</span><span class='val'>"));
  webServer.sendContent(String(WiFi.RSSI()) + " dBm");
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>Client ID</span><span class='val'>"));
  webServer.sendContent(clientId);
  webServer.sendContent(F("</span></div><div class='row'><span class='lbl'>Firmware</span><span class='val'>"));
  webServer.sendContent(FW_VERSION);
  webServer.sendContent(F("</span></div></div>"));

  // Config form
  webServer.sendContent(F("<form method='POST' action='/save'><div class='card'><div class='h'>Device</div>"));
  webServer.sendContent(F("<label>Device Name</label><input name='name' value='")); webServer.sendContent(htmlEscape(cfg_device_name)); webServer.sendContent(F("'>"));
  webServer.sendContent(F("<label>Zone</label><input name='zone' value='")); webServer.sendContent(htmlEscape(cfg_device_zone)); webServer.sendContent(F("'>"));
  webServer.sendContent(F("<label>Temp Offset &deg;C (calibration)</label>"
                          "<input name='toff' type='number' step='0.01' min='-20' max='20' value='"));
  webServer.sendContent(htmlEscape(cfg_temp_offset));
  webServer.sendContent(F("'><div style='font-size:.65rem;color:#64748b;margin-top:4px'>"
                          "Reference minus Raw. E.g. thermometer 4.00, raw 4.35 &rarr; enter -0.35</div>"));
  webServer.sendContent(F("</div><div class='card'><div class='h'>MQTT Broker</div>"));
  webServer.sendContent(F("<label>Server</label><input name='srv' value='")); webServer.sendContent(htmlEscape(cfg_mqtt_server)); webServer.sendContent(F("'>"));
  webServer.sendContent(F("<div class='g2'><div><label>Port</label><input name='port' value='")); webServer.sendContent(htmlEscape(cfg_mqtt_port)); webServer.sendContent(F("'></div>"));
  webServer.sendContent(F("<div><label>Username</label><input name='user' value='")); webServer.sendContent(htmlEscape(cfg_mqtt_user)); webServer.sendContent(F("'></div></div>"));
  webServer.sendContent(F("<label>Password</label><input type='password' name='pass' placeholder='unchanged'>"));
  webServer.sendContent(F("</div><div class='card'><div class='h'>Google Sheets</div>"));
  webServer.sendContent(F("<label>Script ID</label><input name='sheets' value='")); webServer.sendContent(htmlEscape(cfg_sheets_id)); webServer.sendContent(F("'>"));
  webServer.sendContent(F("</div><div class='card'><div class='h'>Firmware Update</div>"));
  webServer.sendContent(F("<label>Firmware URL (.bin)</label><input name='ota' value='")); webServer.sendContent(htmlEscape(cfg_ota_url)); webServer.sendContent(F("'>"));
  webServer.sendContent(F("<div class='row' style='margin-top:6px'><span class='lbl'>Current Version</span><span class='val'>")); webServer.sendContent(FW_VERSION); webServer.sendContent(F("</span></div>"));
  webServer.sendContent(F("</div><button type='submit' class='btn btn-s'>Save &amp; Apply</button></form>"));

  // Upload sits outside the settings form on purpose: a file input cannot ride
  // along in the same POST, and pushing an image is a different intent from
  // saving settings. This path needs no update server at all, which is what
  // makes it usable from a laptop standing next to the fridge.
  webServer.sendContent(F(
    "<div class='card'><div class='h'>Upload Firmware</div>"
    "<form method='POST' action='/upload' enctype='multipart/form-data'>"
    "<label>Choose .bin file</label>"
    "<input type='file' name='fw' accept='.bin' required "
    "style='padding:8px;font-size:.8rem'>"
    "<button type='submit' class='btn btn-s' style='margin-top:10px' "
    "onclick=\"return confirm('Flash this file now? The device reboots when done.')\">"
    "&#11014; Upload &amp; Flash</button></form>"
    "<div style='font-size:.65rem;color:#64748b;margin-top:8px'>"
    "Pick the firmware.bin built for this board. Wrong-chip images are rejected.</div>"
    "</div>"));
  // Actions card
  webServer.sendContent(F("<div class='card'><div class='h'>Actions</div>"
    "<form method='POST' action='/update'><button type='submit' class='btn btn-s' "
    "onclick=\"return confirm('Flash firmware now?')\">&#128640; Flash Firmware Now</button></form>"
    "<form method='POST' action='/sendip'><button type='submit' class='btn btn-s' "
    "style='background:linear-gradient(135deg,#3b82f6,#8b5cf6);margin-top:8px' "
    "onclick=\"return confirm('Send IP via MQTT?')\">Send IP via MQTT</button></form>"
    "<form method='POST' action='/reboot'><button type='submit' class='btn btn-r' "
    "onclick=\"return confirm('Reboot device?')\">Reboot</button></form>"
    "</div>"));
  webServer.sendContent(F("</div></body></html>"));
  webServer.sendContent("");
}

void handleSave() {
  if (!requireAuth()) return;
  if (webServer.method() != HTTP_POST) { webServer.send(405, "text/plain", "POST only"); return; }
  if (webServer.hasArg("name"))   strncpy(cfg_device_name, webServer.arg("name").c_str(), sizeof(cfg_device_name) - 1);
  if (webServer.hasArg("zone"))   strncpy(cfg_device_zone, webServer.arg("zone").c_str(), sizeof(cfg_device_zone) - 1);
  if (webServer.hasArg("srv"))    strncpy(cfg_mqtt_server, webServer.arg("srv").c_str(), sizeof(cfg_mqtt_server) - 1);
  if (webServer.hasArg("port"))   strncpy(cfg_mqtt_port, webServer.arg("port").c_str(), sizeof(cfg_mqtt_port) - 1);
  if (webServer.hasArg("user"))   strncpy(cfg_mqtt_user, webServer.arg("user").c_str(), sizeof(cfg_mqtt_user) - 1);
  if (webServer.hasArg("pass") && webServer.arg("pass").length() > 0)
    strncpy(cfg_mqtt_pass, webServer.arg("pass").c_str(), sizeof(cfg_mqtt_pass) - 1);
  if (webServer.hasArg("sheets")) strncpy(cfg_sheets_id, webServer.arg("sheets").c_str(), sizeof(cfg_sheets_id) - 1);
  if (webServer.hasArg("toff"))   strncpy(cfg_temp_offset, webServer.arg("toff").c_str(), sizeof(cfg_temp_offset) - 1);
  if (webServer.hasArg("ota"))    strncpy(cfg_ota_url, webServer.arg("ota").c_str(), sizeof(cfg_ota_url) - 1);
  saveConfig();
  mqttClient.disconnect();
  applyConfig();
  webServer.sendHeader("Location", "/");
  webServer.send(303);
}

void handleReboot() {
  if (!requireAuth()) return;
  webServer.send(200, "text/html", "<html><body style='background:#0f172a;color:#f8fafc;font-family:system-ui;text-align:center;padding:60px'>"
    "<h2>Rebooting...</h2><p>Reconnecting in 10s</p><script>setTimeout(()=>location='/',10000)</script></body></html>");
  // A planned reboot is a clean disconnect, so the Last Will never fires.
  if (mqttClient.connected()) {
    mqttClient.publish(statusTopic, "offline", true);
    mqttClient.disconnect();
  }
  delay(500);
  ESP.restart();
}

void handleApi() {
  char json[320];
  snprintf(json, sizeof(json),
    "{\"temp\":%.2f,\"raw\":%.2f,\"offset\":%.2f,\"ok\":%s,\"mqtt\":%s,\"name\":\"%s\",\"zone\":\"%s\","
    "\"pin\":%d,\"ip\":\"%s\",\"rssi\":%d,\"fw\":\"%s\"}",
    sensorOk ? lastTemp : 0.0, sensorOk ? lastTempRaw : 0.0, tempOffset,
    sensorOk ? "true" : "false",
    mqttClient.connected() ? "true" : "false",
    cfg_device_name, cfg_device_zone, activeSensorPin,
    WiFi.localIP().toString().c_str(), WiFi.RSSI(), FW_VERSION);
  webServer.send(200, "application/json", json);
}

/**
 * Probes every candidate pin and reports what answers, so a technician can find
 * a miswired probe without a serial cable. The backend has been calling this
 * route (GET /api/scan, basic auth) since before it existed here.
 *
 * Scanning builds throwaway OneWire buses on the stack and never touches the
 * global `sensors`, so the reading loop keeps running while this executes.
 */
void handleScan() {
  if (!requireAuth()) return;
  String json = "{\"active_pin\":" + String(activeSensorPin) + ",\"pins\":[";
  int found = 0;
  for (int i = 0; i < SCAN_COUNT; i++) {
    OneWire ow(SCAN_PINS[i]);
    DallasTemperature ds(&ow);
    ds.begin();
    int count = ds.getDeviceCount();
    if (count > 0) found++;
    if (i) json += ",";
    json += "{\"label\":\"" + String(SCAN_LABELS[i]) + "\",\"gpio\":" + String(SCAN_PINS[i]) +
            ",\"devices\":" + String(count) + "}";
  }
  json += "],\"found\":" + String(found) + ",\"fw\":\"" + String(FW_VERSION) + "\"}";
  webServer.send(200, "application/json", json);
}

// Guards the streamed body: the upload handler runs before the route handler,
// so without its own check an unauthenticated client could push a whole image
// and only be refused afterwards.
bool uploadAuthorized = false;

/**
 * Runs once the whole .bin has been received. Answers first, then reboots, so
 * the browser gets a page instead of a dropped connection.
 */
void handleUploadDone() {
  if (!requireAuth()) return;
  bool ok = uploadAuthorized && !Update.hasError();
  webServer.sendHeader("Connection", "close");
  webServer.send(200, "text/html", String(
    "<html><head><meta charset='utf-8'></head>"
    "<body style='background:#0f172a;color:#f8fafc;font-family:system-ui;text-align:center;padding:60px'>") +
    (ok ? "<h2 style='color:#22c55e'>Update Complete</h2><p>Rebooting into the new firmware...</p>"
          "<script>setTimeout(()=>location='/',12000)</script>"
        : "<h2 style='color:#ef4444'>Update Failed</h2><p>The image was rejected. The old firmware is still running.</p>"
          "<script>setTimeout(()=>location='/',5000)</script>") +
    "</body></html>");
  if (!ok) return;
  delay(500);
  // Say goodbye by hand: a reboot is a clean disconnect, so the Last Will never
  // fires and dashboards would otherwise show this node as online while it is
  // busy restarting.
  if (mqttClient.connected()) {
    mqttClient.publish(statusTopic, "offline", true);
    mqttClient.disconnect();
  }
  delay(200);
  ESP.restart();
}

/** Streams the uploaded image straight into the OTA partition. */
void handleUploadData() {
  HTTPUpload& up = webServer.upload();

  if (up.status == UPLOAD_FILE_START) {
    uploadAuthorized = webServer.authenticate(WEB_USER, WEB_PASS);
    if (!uploadAuthorized) { Serial.println("Upload rejected: not authorised"); return; }
    Serial.printf("Upload starting: %s\n", up.filename.c_str());
#if defined(ESP32)
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
#else
    uint32_t maxSketch = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (!Update.begin(maxSketch)) Update.printError(Serial);
#endif
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!uploadAuthorized) return;
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_END) {
    if (!uploadAuthorized) return;
    if (Update.end(true)) Serial.printf("Upload done: %u bytes\n", up.totalSize);
    else Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.end();
    Serial.println("Upload aborted");
  }
}

void handleUpdate() {
  if (!requireAuth()) return;
  webServer.send(200, "text/html",
    "<html><body style='background:#0f172a;color:#f8fafc;font-family:system-ui;text-align:center;padding:60px'>"
    "<h2>Updating Firmware...</h2><p>Please wait. Device will reboot when done.</p>"
    "<p>If update fails, device will return in 30s</p>"
    "<script>setTimeout(()=>location='/',30000)</script></body></html>");
  delay(500);
  checkHttpOTA();
}

void handleSendIP() {
  if (!requireAuth()) return;
  char ipMsg[128];
  snprintf(ipMsg, sizeof(ipMsg),
    "{\"name\":\"%s\",\"ip\":\"%s\",\"mac\":\"%s\",\"rssi\":%d,\"fw\":\"%s\"}",
    cfg_device_name, WiFi.localIP().toString().c_str(),
    WiFi.macAddress().c_str(), WiFi.RSSI(), FW_VERSION);
  char ipTopic[80];
  snprintf(ipTopic, sizeof(ipTopic), "factory/%s/ip/%s", cfg_device_zone, cfg_device_name);
  bool ok = false;
  if (mqttClient.connected()) {
    ok = mqttClient.publish(ipTopic, ipMsg);
  }
  String html = "<html><body style='background:#0f172a;color:#f8fafc;font-family:system-ui;text-align:center;padding:60px'>";
  if (ok) {
    html += "<h2 style='color:#22c55e'>IP Sent!</h2>";
    html += "<p>Published to: " + String(ipTopic) + "</p>";
    html += "<p>" + String(ipMsg) + "</p>";
  } else {
    html += "<h2 style='color:#ef4444'>Send Failed</h2>";
    html += "<p>MQTT not connected or publish failed</p>";
  }
  html += "<script>setTimeout(()=>location='/',3000)</script></body></html>";
  webServer.send(200, "text/html", html);
}

void setupWebServer() {
  webServer.on("/", HTTP_GET, handleRoot);
  webServer.on("/save", HTTP_POST, handleSave);
  webServer.on("/reboot", HTTP_POST, handleReboot);
  webServer.on("/update", HTTP_POST, handleUpdate);
  webServer.on("/upload", HTTP_POST, handleUploadDone, handleUploadData);
  webServer.on("/sendip", HTTP_POST, handleSendIP);
  webServer.on("/api/status", HTTP_GET, handleApi);   // read-only, left open
  webServer.on("/api/scan", HTTP_GET, handleScan);
  webServer.begin();
  Serial.printf("Web Config: http://%s/\n", WiFi.localIP().toString().c_str());
}

void setup() {
  Serial.begin(115200);

  // --- 0. LittleFS + Load Config ---
#if defined(ESP32)
  // The ESP32 core formats for us when asked; the 8266 core needs telling.
  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");
#else
  if (!LittleFS.begin()) { LittleFS.format(); LittleFS.begin(); }
#endif
  loadConfig();

  // Auto-detect sensor pin
  int pin = scanSensorPin();
  initSensor(pin);

  // --- 1. Device identity from MAC (needed before the portal, so its AP name
  //        tells one fridge from another when 30 of them are in range) ---
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(clientId, sizeof(clientId), "ESP-%02X%02X%02X", mac[3], mac[4], mac[5]);

  // --- 2. WiFiManager: auto-connect or start config portal ---
  WiFiManager wm;
  // wm.resetSettings();  // Uncomment to clear saved WiFi for testing
  wm.setTitle("Cold Chain Sensor");
  // Kept in PROGMEM and copied only for as long as the portal object lives,
  // so 1.5KB of CSS costs no permanent RAM.
  wm.setCustomHeadElement(String(FPSTR(PORTAL_CSS)).c_str());

  // Deliberately no "update" or "erase": the portal answers to anyone within
  // radio range, and those two are firmware upload and credential wipe.
  const char* portalMenu[] = { "wifi", "info", "sep", "restart" };
  wm.setMenu(portalMenu, 4);

  // Stop broadcasting after 5 minutes. A fridge that merely lost WiFi should go
  // back to retrying, not sit in a corridor as an access point overnight.
  wm.setConfigPortalTimeout(300);

  // Name and zone are asked for during provisioning, so a new node is finished
  // in one visit instead of "join WiFi, find the IP, open the web page".
  WiFiManagerParameter p_name("name", "Device Name", cfg_device_name, sizeof(cfg_device_name) - 1);
  WiFiManagerParameter p_zone("zone", "Zone (e.g. OPD)", cfg_device_zone, sizeof(cfg_device_zone) - 1);
  wm.addParameter(&p_name);
  wm.addParameter(&p_zone);

  char apName[32];
  snprintf(apName, sizeof(apName), "ColdChain-%s", clientId);
  bool res;
  if (strlen(PORTAL_AP_PASSWORD) >= 8) {
    res = wm.autoConnect(apName, PORTAL_AP_PASSWORD);
  } else {
    Serial.println("WARNING: config portal AP is OPEN — set PORTAL_AP_PASSWORD (8+ chars) before deploying");
    res = wm.autoConnect(apName);
  }
  if (!res) {
    Serial.println("Failed to connect. Restarting...");
    ESP.restart();
  }
  Serial.println("Connected to WiFi successfully!");

  // Keep anything typed into the portal.
  bool provisioned = false;
  if (strlen(p_name.getValue()) && strcmp(p_name.getValue(), cfg_device_name) != 0) {
    strncpy(cfg_device_name, p_name.getValue(), sizeof(cfg_device_name) - 1);
    provisioned = true;
  }
  if (strlen(p_zone.getValue()) && strcmp(p_zone.getValue(), cfg_device_zone) != 0) {
    strncpy(cfg_device_zone, p_zone.getValue(), sizeof(cfg_device_zone) - 1);
    provisioned = true;
  }
  if (provisioned) saveConfig();

  // --- 3. Apply MQTT config ---
  applyConfig();

  // --- 4. OTA Setup ---
  setupOTA();

  // --- 5. Web Config Server ---
  setupWebServer();

  Serial.printf("Device Name: %s\n", cfg_device_name);
  Serial.printf("Client ID:   %s\n", clientId);
  Serial.printf("MQTT Topic:  %s\n", topic);
  Serial.printf("MQTT Broker: %s:%s\n", cfg_mqtt_server, cfg_mqtt_port);
}

#if ENABLE_ARDUINO_OTA
void setupOTA() {
  ArduinoOTA.setHostname(clientId);
  ArduinoOTA.setPassword("admin");
  ArduinoOTA.onStart([]() {
    Serial.println("OTA: Update starting...");
    // A clean disconnect suppresses the Last Will, so say goodbye by hand.
    if (mqttClient.connected()) mqttClient.publish(statusTopic, "offline", true);
    mqttClient.disconnect();
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\nOTA: Done. Rebooting...");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("OTA: %u%%\r", progress * 100 / total);
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]: ", error);
    if (error == OTA_AUTH_ERROR) Serial.println("Auth Failed");
    else if (error == OTA_BEGIN_ERROR) Serial.println("Begin Failed");
    else if (error == OTA_CONNECT_ERROR) Serial.println("Connect Failed");
    else if (error == OTA_RECEIVE_ERROR) Serial.println("Receive Failed");
    else if (error == OTA_END_ERROR) Serial.println("End Failed");
  });
  ArduinoOTA.begin();
  Serial.println("OTA ready");
}

#else
void setupOTA() { Serial.println("ArduinoOTA disabled to fit the OTA budget"); }
#endif

void checkHttpOTA() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (strlen(cfg_ota_url) == 0) { Serial.println("HTTP OTA: No URL configured"); return; }

  Serial.printf("HTTP OTA: Checking %s ...\n", cfg_ota_url);
  WiFiClient otaClient;
#ifdef LED_BUILTIN
  HttpUpdater.setLedPin(LED_BUILTIN, LOW);
#endif
  HttpUpdater.rebootOnUpdate(true);

  // The ESP32 core has no setAuthorization() on HTTPUpdate, but its HTTPClient
  // reads credentials out of a user:pass@host URL, so basic auth still reaches
  // the update server on both chips.
#if defined(ESP32)
  String otaUrl(cfg_ota_url);
  if (strlen(OTA_HTTP_USER) > 0 && otaUrl.startsWith("http://")) {
    otaUrl = "http://" + String(OTA_HTTP_USER) + ":" + String(OTA_HTTP_PASS) +
             "@" + otaUrl.substring(7);
  }
  t_httpUpdate_return ret = HttpUpdater.update(otaClient, otaUrl, FW_VERSION);
#else
  HttpUpdater.setAuthorization(OTA_HTTP_USER, OTA_HTTP_PASS);
  t_httpUpdate_return ret = HttpUpdater.update(otaClient, cfg_ota_url, FW_VERSION);
#endif

  switch (ret) {
    case HTTP_UPDATE_FAILED:
      Serial.printf("HTTP OTA: Failed (%d): %s\n",
                    HttpUpdater.getLastError(),
                    HttpUpdater.getLastErrorString().c_str());
      break;
    case HTTP_UPDATE_NO_UPDATES:
      Serial.println("HTTP OTA: No new firmware");
      break;
    case HTTP_UPDATE_OK:
      Serial.println("HTTP OTA: Updated! Rebooting...");
      break;
  }
}

void sendToGoogleSheets(float temp) {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure httpsClient;
  httpsClient.setInsecure();
#if !defined(ESP32)
  // Trims the TLS buffers to fit the 8266's heap; the ESP32 has room to spare
  // and its client offers no such knob.
  httpsClient.setBufferSizes(512, 512);
#endif

  HTTPClient http;
  // GAS Web App redirects from script.google.com -> script.googleusercontent.com
  // (cross-origin), so we MUST follow redirects loosely or the GET will stop at 302.
  // The id must be the same "<zone>/<name>" the dashboard asks for, so history
  // survives a board swap — the old MAC-derived ESP-XXXXXX did not.
  String url = "https://script.google.com/macros/s/" + String(cfg_sheets_id) + "/exec" +
               "?id="   + String(cfg_device_zone) + "%2F" + String(cfg_device_name) +
               "&name=" + String(cfg_device_name) +
               "&zone=" + String(cfg_device_zone) +
               "&temp=" + String(temp, 2) +
               "&ip="   + WiFi.localIP().toString();
  if (strlen(SHEETS_INGEST_KEY) > 0) url += "&key=" + String(SHEETS_INGEST_KEY);

  Serial.print("Logging to Sheets: ");
  if (http.begin(httpsClient, url)) {
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    http.setRedirectLimit(3);
    http.setTimeout(15000);
    int httpCode = http.GET();
    if (httpCode > 0) {
      String body = http.getString();
      Serial.printf("Done. Code: %d Body: %s\n", httpCode, body.c_str());
    } else {
      Serial.printf("Failed. Error: %s\n", http.errorToString(httpCode).c_str());
    }
    http.end();
  } else {
    Serial.println("http.begin() failed");
  }
}

void reconnect() {
  // Sticky for the rest of this boot: once the broker has shown it will not
  // accept our will, there is no point offering it on every retry.
  static bool useWill = true;

  while (!mqttClient.connected()) {
    Serial.print("Connecting to HiveMQ...");

    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi lost. Waiting for auto-reconnect...");
      return;
    }

    // Retained Last Will: if this node drops off the air without a clean
    // disconnect, the broker publishes "offline" for us and the dashboard shows
    // it immediately instead of waiting out the stale timeout.
    bool ok = useWill
      ? mqttClient.connect(clientId, cfg_mqtt_user, cfg_mqtt_pass,
                           statusTopic, 1, true, "offline")
      : mqttClient.connect(clientId, cfg_mqtt_user, cfg_mqtt_pass);

    if (ok) {
      Serial.println(useWill ? "connected!" : "connected (no Last Will)");
      if (useWill) mqttClient.publish(statusTopic, "online", true);
      return;
    }

    // A broker whose ACL only allows factory/+/temp/+ rejects the whole CONNECT
    // because the will topic is out of bounds — the node would never report
    // again over a feature that only makes offline detection faster. Drop the
    // will and carry on; temperatures matter more than instant alerts.
    int rc = mqttClient.state();
    if (useWill && (rc == 4 || rc == 5)) {
      useWill = false;
      Serial.printf("rejected with Last Will (rc=%d) — retrying without it. "
                    "Grant publish on %s to restore instant offline alerts.\n", rc, statusTopic);
      continue;
    }

    Serial.print("failed, rc=");
    Serial.print(rc);
    Serial.println(" — retry in 5s");
    delay(5000);
  }
}

void loop() {
#if ENABLE_ARDUINO_OTA
  ArduinoOTA.handle();
#endif
  webServer.handleClient();

  if (!mqttClient.connected()) {
    reconnect();
  }
  mqttClient.loop();

  unsigned long now = millis();

  // --- 1. Dashboard Update: publish temp every 10s ---
  if (now - lastMqttMsg > MQTT_INTERVAL) {
    lastMqttMsg = now;
    float t = readCalibratedTemp();
    if (!isnan(t)) {
      char msg[128];
      snprintf(msg, sizeof(msg), "{\"t\":%.2f,\"ip\":\"%s\",\"rssi\":%d,\"fw\":\"%s\"}",
               t, WiFi.localIP().toString().c_str(), WiFi.RSSI(), FW_VERSION);
      // Retained: MQTT keeps no history, so without this a dashboard that just
      // opened shows an empty grid until every fridge happens to publish again.
      // The retained Last Will on the status topic is what keeps a stale value
      // from passing as current — the broker marks the node offline the moment
      // it drops, whatever temperature is still sitting on the temp topic.
      mqttClient.publish(topic, msg, true);
      Serial.printf("MQTT Sent: %s → %s\n", msg, topic);
    } else {
      // Say so out loud rather than going quiet. A node whose probe has failed
      // used to publish nothing at all, which on the dashboard is
      // indistinguishable from a node that lost power — OPD-02 sat like that
      // for weeks. Reporting the fault keeps the node visibly alive and tells
      // the technician to bring a probe, not to go hunting for a dead board.
      char msg[128];
      snprintf(msg, sizeof(msg), "{\"err\":\"sensor\",\"ip\":\"%s\",\"rssi\":%d,\"fw\":\"%s\"}",
               WiFi.localIP().toString().c_str(), WiFi.RSSI(), FW_VERSION);
      mqttClient.publish(topic, msg, true);
      Serial.println("Sensor read error! (reported as err=sensor)");
    }
  }

  // --- 2. HTTP OTA Check: after 10 min of uptime, then every 6 hours ---
  if (now > OTA_FIRST_CHECK_DELAY &&
      (lastOtaCheck == 0 || now - lastOtaCheck > OTA_CHECK_INTERVAL)) {
    lastOtaCheck = now;
    checkHttpOTA();
  }

  // --- 3. Database Update: log to Google Sheets every 30 min ---
  // Deliberately no log at boot. A node that reboots every couple of minutes —
  // flaky WiFi, brown-out, an OTA loop — used to write a row on every single
  // boot, which is how the sheet filled with entries minutes apart instead of
  // the intended half-hourly record. With `lastSheetsMsg` starting at 0 the
  // first row lands once the node has been up for a full interval, so only a
  // node that is actually stable gets to write history. Real-time visibility
  // is MQTT's job, not the sheet's.
  if (now - lastSheetsMsg > SHEETS_INTERVAL) {
    lastSheetsMsg = now;
    float t = readCalibratedTemp();
    if (!isnan(t)) {
      sendToGoogleSheets(t);
    }
  }
}
