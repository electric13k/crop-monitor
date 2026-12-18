#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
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
const uint8_t DISPLAY_CLK = 18;
const uint8_t DISPLAY_DIO = 19;
TM1637Display display(DISPLAY_CLK, DISPLAY_DIO);

// ESP32 DevKit button inputs. Connect each button output to its GPIO and GND.
const uint8_t BUTTON_ON = 4;
const uint8_t BUTTON_OFF = 5;
const uint8_t BUTTON_BACK = 13;
const uint8_t BUTTON_NEXT = 14;
const uint8_t BUTTON_DECREASE = 25;
const uint8_t BUTTON_INCREASE = 26;
const uint8_t BUTTON_OK = 27;
const uint8_t BUTTON_CANCEL = 33;
const uint8_t BUTTON_PINS[8] = { BUTTON_ON, BUTTON_OFF, BUTTON_BACK, BUTTON_NEXT, BUTTON_DECREASE, BUTTON_INCREASE, BUTTON_OK, BUTTON_CANCEL };
HardwareSerial UnoSerial(2);
const uint8_t UNO_RX2 = 16;
const uint8_t UNO_TX2 = 17;

String serialLine;
String lastJson = "{}";
uint8_t lastButtons = 0xFF;
unsigned long lastButtonRead = 0;
enum MenuMode : uint8_t { MENU_RUN, MENU_CROP, MENU_HEIGHT };
MenuMode menuMode = MENU_RUN;
int selectedCrop = 0;
int selectedHeight = 30;
const char *cropNames[] = { "CUSTOM", "TOMATO", "PEPPER", "CUCUMBER", "LETTUCE", "SPINACH", "BASIL", "MINT", "STRAWBERRY", "BEAN", "RADISH", "MARIGOLD" };
const uint8_t CROP_COUNT = sizeof(cropNames) / sizeof(cropNames[0]);

int cropIndexFromName(const String &name) {
  for (uint8_t i = 0; i < CROP_COUNT; i++) if (name == cropNames[i]) return i;
  return 0;
}
unsigned long lastSync = 0;
unsigned long lastConfigPoll = 0;
long lastRefillSeq = 0;
unsigned long lastDisplay = 0;
unsigned long lastWifiAttempt = 0;
uint8_t displayPage = 0;
unsigned long lastBlink = 0;
bool displayVisible = true;
String lastUi = "";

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
    case 't': return 0x78; default: return 0;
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
  else if (displayPage == 5) showLabeledValue('t', (int)numberFromJson(lastJson, "tank"), ' ');
  else showLabeledValue('E', (int)numberFromJson(lastJson, "alerts"), ' ');
}

void showPage() {
  unsigned long now = millis();
  if (menuMode != MENU_RUN) {
    if (now - lastBlink >= 450UL) {
      lastBlink = now;
      displayVisible = !displayVisible;
    }
    if (!displayVisible) { display.clear(); return; }
    if (menuMode == MENU_CROP) showLabeledValue('C', selectedCrop, ' ');
    else showLabeledValue('h', selectedHeight, 'C');
    return;
  }
  String ui = stringFromJson(lastJson, "ui", "RUN");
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

void sendUno(const String &command) {
  UnoSerial.println(command);
}

bool newButton(uint8_t current, uint8_t index) {
  return !(current & (1 << index)) && (lastButtons & (1 << index));
}

void handleButtons() {
  unsigned long now = millis();
  if (now - lastButtonRead < 70UL) return;
  lastButtonRead = now;
  uint8_t buttons = 0xFF;
  for (uint8_t i = 0; i < 8; i++) if (digitalRead(BUTTON_PINS[i]) == LOW) buttons &= ~(1 << i);
  if (newButton(buttons, 0)) sendUno("ON");
  if (newButton(buttons, 1)) { sendUno("OFF"); menuMode = MENU_RUN; }
  if (newButton(buttons, 2)) {
    if (menuMode == MENU_RUN) menuMode = MENU_CROP;
    else if (menuMode == MENU_CROP) selectedCrop = (selectedCrop + CROP_COUNT - 1) % CROP_COUNT;
    else selectedHeight = max(10, selectedHeight - 5);
    displayVisible = true; lastBlink = now;
  }
  if (newButton(buttons, 3)) {
    if (menuMode == MENU_RUN) menuMode = MENU_CROP;
    else if (menuMode == MENU_CROP) selectedCrop = (selectedCrop + 1) % CROP_COUNT;
    else selectedHeight = min(150, selectedHeight + 5);
    displayVisible = true; lastBlink = now;
  }
  if (newButton(buttons, 4) && menuMode == MENU_HEIGHT) selectedHeight = max(10, selectedHeight - 5);
  if (newButton(buttons, 5) && menuMode == MENU_HEIGHT) selectedHeight = min(150, selectedHeight + 5);
  if (newButton(buttons, 6)) {
    if (menuMode == MENU_CROP) {
      sendUno("CFG crop=" + String(selectedCrop));
      menuMode = MENU_HEIGHT;
    } else if (menuMode == MENU_HEIGHT) {
      sendUno("CFG height=" + String(selectedHeight));
      sendUno("CALIBRATE");
      menuMode = MENU_RUN;
    }
    displayVisible = true; lastBlink = now;
  }
  if (newButton(buttons, 7)) { menuMode = MENU_RUN; displayVisible = true; }
  lastButtons = buttons;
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
  WiFiClientSecure client;
  client.setInsecure(); // Prototype mode; use a CA certificate for production.
  HTTPClient http;
  if (!http.begin(client, CLOUDFLARE_INGEST_URL)) return false;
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
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  if (!http.begin(client, url)) return;
  int status = http.GET();
  if (status == HTTP_CODE_OK) {
    String config = http.getString();
    String command = "CFG crop=" + String(cropIndexFromName(stringFromJson(config, "crop", "CUSTOM"))) +
      " soilMin=" + String(numberFromJson(config, "soilMin", 35), 1) +
      " tMin=" + String(numberFromJson(config, "tempMin", 15), 1) +
      " tMax=" + String(numberFromJson(config, "tempMax", 32), 1) +
      " hMin=" + String(numberFromJson(config, "humMin", 40), 1) +
      " hMax=" + String(numberFromJson(config, "humMax", 85), 1) +
      " height=" + String(numberFromJson(config, "targetHeightCm", 30), 0);
    UnoSerial.println(command);
    long refillSeq = (long)numberFromJson(config, "refillSeq", 0);
    if (refillSeq > lastRefillSeq) {
      Serial.println("REFILL");
      lastRefillSeq = refillSeq;
    }
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  UnoSerial.begin(9600, SERIAL_8N1, UNO_RX2, UNO_TX2);
  for (uint8_t i = 0; i < 8; i++) pinMode(BUTTON_PINS[i], INPUT_PULLUP);
  LittleFS.begin();
  display.setBrightness(2, false);
  display.clear();
  connectWifi();
}

void loop() {
  connectWifi();
  pollConfig();
  handleButtons();
  while (UnoSerial.available()) {
    char c = (char)UnoSerial.read();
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
