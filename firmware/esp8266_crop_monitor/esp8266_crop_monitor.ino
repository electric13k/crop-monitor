#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <LittleFS.h>
#include <TM1637Display.h>

// ---------- User configuration ----------
const char *WIFI_SSID = "YOUR_WIFI_NAME";
const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char *CLOUDFLARE_INGEST_URL = "https://YOUR_PROJECT.pages.dev/api/ingest";
const char *INGEST_TOKEN = "CHANGE_THIS_TOKEN";
const char *DEVICE_ID = "crop-monitor-01";

const char *QUEUE_FILE = "/reading_queue.ndjson";
const size_t MAX_QUEUE_BYTES = 24000;

// HW-069 / TM1637 display
const uint8_t DISPLAY_CLK = D1; // GPIO5
const uint8_t DISPLAY_DIO = D2; // GPIO4
TM1637Display display(DISPLAY_CLK, DISPLAY_DIO);

String serialLine;
String lastJson = "{}";
unsigned long lastSync = 0;
unsigned long lastConfigPoll = 0;
long lastCalibrationSeq = 0;
unsigned long lastDisplay = 0;
unsigned long lastWifiAttempt = 0;
uint8_t displayPage = 0;
unsigned long lastBlink = 0;
bool displayVisible = true;
String lastUi = "";
String lastCalState = "";

float numberFromJson(const String &json, const String &key, float fallback = 0) {
  String marker = "\"" + key + "\":";
  int p = json.indexOf(marker);
  if (p < 0) return fallback;
  p += marker.length();
  while (p < (int)json.length() && (json[p] == ' ' || json[p] == '"')) p++;
  int e = p;
  while (e < (int)json.length() && String("-+.0123456789").indexOf(json[e]) >= 0) e++;
  return json.substring(p, e).toFloat();
}

String stringFromJson(const String &json, const String &key, const String &fallback = "") {
  String marker = "\"" + key + "\":\"";
  int p = json.indexOf(marker);
  if (p < 0) return fallback;
  p += marker.length();
  int e = json.indexOf('"', p);
  return e < 0 ? fallback : json.substring(p, e);
}

void connectWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - lastWifiAttempt < 10000UL) return;
  lastWifiAttempt = millis();
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

uint8_t segmentFor(char c) {
  switch (c) {
    case 'C': return 0x39; case 'E': return 0x79; case 'H': return 0x76;
    case 'S': return 0x6D; case 'd': return 0x5E; case 'h': return 0x74;
    case 't': return 0x78; case 'r': return 0x50; default: return 0;
  }
}

void showLabeledValue(char label, int value, char unit) {
  value = constrain(value, 0, 999);
  uint8_t out[4];
  if (value <= 99) {
    out[0] = segmentFor(label);
    out[1] = display.encodeDigit((value / 10) % 10);
    out[2] = display.encodeDigit(value % 10);
    out[3] = segmentFor(unit);
  } else {
    out[0] = segmentFor(label);
    out[1] = display.encodeDigit((value / 100) % 10);
    out[2] = display.encodeDigit((value / 10) % 10);
    out[3] = display.encodeDigit(value % 10);
  }
  display.setSegments(out);
}

void renderPage() {
  if (displayPage == 0) showLabeledValue('t', (int)numberFromJson(lastJson, "t"), 'C');
  else if (displayPage == 1) showLabeledValue('H', (int)numberFromJson(lastJson, "h"), ' ');
  else if (displayPage == 2) showLabeledValue('S', (int)numberFromJson(lastJson, "s1"), ' ');
  else if (displayPage == 3) showLabeledValue('h', (int)numberFromJson(lastJson, "plantHeight"), 'C');
  else if (displayPage == 4) showLabeledValue('d', (int)numberFromJson(lastJson, "plantDistance"), 'C');
  else if (displayPage == 5) showLabeledValue('r', (int)numberFromJson(lastJson, "waterReminder"), ' ');
  else showLabeledValue('E', (int)numberFromJson(lastJson, "alerts"), ' ');
}

void showPage() {
  unsigned long now = millis();
  String ui = stringFromJson(lastJson, "ui", "RUN");
  String calState = stringFromJson(lastJson, "calState", "IDLE");
  if (calState != "IDLE" && calState != "SAVED" && calState != "CANCELLED") {
    if (calState != lastCalState) { lastCalState = calState; displayVisible = true; lastBlink = now; }
    if (now - lastBlink >= 700UL) { lastBlink = now; displayVisible = !displayVisible; }
    if (!displayVisible) { display.clear(); return; }
    int index = (int)numberFromJson(lastJson, "calIndex", 0) + 1;
    int angle = (int)numberFromJson(lastJson, "calAngle", 90);
    if (calState == "ROW") showLabeledValue('d', (int)numberFromJson(lastJson, "calRow", 0), 'C');
    else if (calState == "SIDE") showLabeledValue('d', (int)numberFromJson(lastJson, "calSide", 0), 'C');
    else if (calState == "TOP") showLabeledValue('h', (int)numberFromJson(lastJson, "calTop", 0), 'C');
    else if (calState == "REVIEW") showLabeledValue('h', (int)numberFromJson(lastJson, "calHeight", 0), 'C');
    else if (calState == "ERROR") showLabeledValue('E', index, ' ');
    else if (calState == "SELECT") showLabeledValue('C', index, ' ');
    else showLabeledValue('d', angle, ' ');
    return;
  }
  bool editing = ui.startsWith("EDIT_");
  if (ui != lastUi) {
    lastUi = ui;
    displayVisible = true;
    lastBlink = now;
  }
  if (editing && now - lastBlink >= 450UL) {
    lastBlink = now;
    displayVisible = !displayVisible;
  }
  if (now - lastDisplay >= 2500UL) {
    lastDisplay = now;
    displayPage = (displayPage + 1) % 7;
  }
  if (!displayVisible) { display.clear(); return; }
  if (editing) {
    int editValue = (int)numberFromJson(lastJson, "editValue");
    showLabeledValue('E', editValue, ui == "EDIT_CROP" ? 'C' : 'h');
  } else {
    renderPage();
  }
}

void trimQueueIfNeeded() {
  File source = LittleFS.open(QUEUE_FILE, "r");
  if (!source || source.size() <= MAX_QUEUE_BYTES) { if (source) source.close(); return; }
  String lines[24];
  uint8_t count = 0;
  while (source.available()) {
    String line = source.readStringUntil('\n');
    line.trim();
    if (!line) continue;
    lines[count % 24] = line;
    if (count < 24) count++;
  }
  source.close();
  File out = LittleFS.open("/queue.tmp", "w");
  if (!out) return;
  for (uint8_t i = 0; i < count; i++) out.println(lines[i]);
  out.close();
  LittleFS.remove(QUEUE_FILE);
  LittleFS.rename("/queue.tmp", QUEUE_FILE);
}

void enqueueReading(const String &reading) {
  File file = LittleFS.open(QUEUE_FILE, "a");
  if (!file) return;
  file.println(reading);
  file.close();
  trimQueueIfNeeded();
}

bool postJson(const String &body) {
  if (WiFi.status() != WL_CONNECTED) return false;
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure(); // Prototype mode; use a CA certificate for production.
  HTTPClient http;
  if (!http.begin(*client, CLOUDFLARE_INGEST_URL)) return false;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Ingest-Token", INGEST_TOKEN);
  int status = http.POST(body);
  http.end();
  return status >= 200 && status < 300;
}

void syncQueue() {
  if (WiFi.status() != WL_CONNECTED || millis() - lastSync < 5000UL) return;
  lastSync = millis();
  File source = LittleFS.open(QUEUE_FILE, "r");
  if (!source) return;

  String batch[5];
  uint8_t batchCount = 0;
  while (source.available() && batchCount < 5) {
    String line = source.readStringUntil('\n');
    line.trim();
    if (line.length() > 4) batch[batchCount++] = line;
  }
  source.close();
  if (!batchCount) return;

  String body = "{\"deviceId\":\"" + String(DEVICE_ID) + "\",\"readings\":[";
  for (uint8_t i = 0; i < batchCount; i++) {
    if (i) body += ',';
    body += batch[i];
  }
  body += "]}";
  if (!postJson(body)) return;

  source = LittleFS.open(QUEUE_FILE, "r");
  File out = LittleFS.open("/queue.tmp", "w");
  if (!source || !out) { if (source) source.close(); if (out) out.close(); return; }
  uint8_t skipped = 0;
  while (source.available()) {
    String line = source.readStringUntil('\n');
    if (skipped < batchCount) { skipped++; continue; }
    out.print(line);
  }
  source.close();
  out.close();
  LittleFS.remove(QUEUE_FILE);
  LittleFS.rename("/queue.tmp", QUEUE_FILE);
}

void pollConfig() {
  if (WiFi.status() != WL_CONNECTED || millis() - lastConfigPoll < 60000UL) return;
  lastConfigPoll = millis();
  String url = String(CLOUDFLARE_INGEST_URL);
  url.replace("/api/ingest", "/api/config?deviceId=" + String(DEVICE_ID));
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();
  HTTPClient http;
  if (!http.begin(*client, url)) return;
  int status = http.GET();
  if (status == HTTP_CODE_OK) {
    String config = http.getString();
    String command = "CFG soilMin=" + String(numberFromJson(config, "soilMin", 35), 1) +
      " tMin=" + String(numberFromJson(config, "tempMin", 15), 1) +
      " tMax=" + String(numberFromJson(config, "tempMax", 32), 1) +
      " hMin=" + String(numberFromJson(config, "humMin", 40), 1) +
      " hMax=" + String(numberFromJson(config, "humMax", 85), 1) +
      " height=" + String(numberFromJson(config, "targetHeightCm", 30), 0);
    Serial.println(command);
    // Calibration commands are nested under the "calibration" object in /api/config.
    int calibrationStart = config.indexOf("\"calibration\":");
    int calibrationOpen = calibrationStart >= 0 ? config.indexOf('{', calibrationStart) : -1;
    int calibrationClose = calibrationOpen >= 0 ? config.indexOf('}', calibrationOpen) : -1;
    String calibration = calibrationClose >= calibrationOpen && calibrationOpen >= 0
      ? config.substring(calibrationOpen, calibrationClose + 1) : "{}";
    long calibrationSeq = (long)numberFromJson(calibration, "seq", 0);
    String calibrationAction = stringFromJson(calibration, "action", "");
    if (calibrationSeq > lastCalibrationSeq && calibrationAction.length()) {
      int count = constrain((int)numberFromJson(calibration, "cropCount", 1), 1, 8);
      int index = constrain((int)numberFromJson(calibration, "cropIndex", 0), 0, 7);
      String crop = stringFromJson(calibration, "crop", "CUSTOM");
      String calCommand = "CAL ";
      if (calibrationAction == "START") calCommand += "START " + String(count) + " " + String(index) + " " + crop;
      else if (calibrationAction == "MOVE") calCommand += "MOVE " + String((int)numberFromJson(calibration, "delta", 0));
      else calCommand += calibrationAction;
      Serial.println(calCommand);
      lastCalibrationSeq = calibrationSeq;
    }
  }
  http.end();
}

void setup() {
  Serial.begin(9600);
  LittleFS.begin();
  display.setBrightness(2, false);
  display.clear();
  connectWifi();
}

void loop() {
  connectWifi();
  pollConfig();
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n') {
      serialLine.trim();
      if (serialLine.startsWith("{")) {
        lastJson = serialLine;
        enqueueReading(serialLine); // survives Wi-Fi loss and power-cycle while flash remains mounted
      }
      serialLine = "";
    } else if (serialLine.length() < 700) {
      serialLine += c;
    }
  }
  syncQueue();
  showPage();
}
