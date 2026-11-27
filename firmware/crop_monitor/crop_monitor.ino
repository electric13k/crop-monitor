// Crop monitor firmware for Arduino Uno.
// Libraries: "DHT sensor library" (Adafruit). "Servo" and "EEPROM" are built in.
// Serial 9600 baud. Sends one JSON line per report, JSON event lines for alerts.
// Commands: CFG key=value ..., REFILL, PUMP <ms>, SCAN, LOG, CLEARLOG, TX
//
// Local data log: 14-byte records in EEPROM (about 72 records), written every LOG_INTERVAL_MS.
// Tank volume is also kept in EEPROM so it survives a power cut.
// Ultrasonic link: FSK on the buzzer pin (needs a PASSIVE piezo; an active buzzer will not transmit).
//   Bit 1 = 19000 Hz, bit 0 = 18000 Hz, 40 ms per bit, MSB first.
//   Frame = 8-bit preamble 1,0,1,0,1,0,1,0 | length byte | payload bytes | XOR checksum byte.

#include <Servo.h>
#include <DHT.h>
#include <EEPROM.h>
#include <string.h>
#include <math.h>

// ---------- Pins ----------
const uint8_t PIN_DHT        = 2;   // DHT11 DATA
const uint8_t PIN_PIR        = 3;   // Motion sensor OUT
const uint8_t PIN_SCAN_TRIG  = 4;   // HC-SR04 on servo carriage (plant height)
const uint8_t PIN_SCAN_ECHO  = 5;
const uint8_t PIN_FRONT_TRIG = 6;   // HC-SR04 fixed, forward facing (animal proximity)
const uint8_t PIN_FRONT_ECHO = 7;
const uint8_t PIN_PUMP       = 8;   // MOSFET/relay input, HIGH = pump on
const uint8_t PIN_SERVO      = 9;   // SG90 pan
const uint8_t PIN_BUZZER     = 10;  // passive piezo (needed for ultrasound TX)
const uint8_t PIN_LED_RED    = 11;  // low or empty water, or other alert
const uint8_t PIN_LED_GREEN  = 12;  // water OK and no alerts
const uint8_t PIN_SOIL1      = A0;
const uint8_t PIN_SOIL2      = A1;
const uint8_t PIN_AIR        = A2;  // MQ-135 AOUT

// ---------- Calibration (measure on your build) ----------
const int   SOIL_RAW_DRY         = 800;    // raw reading in air
const int   SOIL_RAW_WET         = 350;    // raw reading in a glass of water
const float SCAN_MOUNT_HEIGHT_CM = 60.0;   // carriage sensor height above soil
const float PUMP_ML_PER_SEC      = 25.0;   // measure with a measuring cup
const float TANK_CAPACITY_ML     = 650.0;
const float SHOT_ML              = 150.0;  // water per watering shot
const float LOW_WATER_ML         = 300.0;  // LED blink and periodic beep below this
const unsigned long WATER_COOLDOWN_MS = 20UL * 60UL * 1000UL;

// ---------- Scan (plant height) ----------
const int   SCAN_START_DEG  = 0;
const int   SCAN_END_DEG    = 180;   // full pan
const int   SCAN_STEP_DEG   = 15;
const int   SCAN_SETTLE_MS  = 250;
const float SCAN_MAX_CM     = 150.0; // ignore echoes beyond this (walls, sky)

// ---------- Timing ----------
const unsigned long REPORT_INTERVAL_MS    = 10000UL;
const unsigned long DETER_COOLDOWN_MS     = 30000UL;
const unsigned long LOW_BEEP_INTERVAL_MS  = 10UL * 60UL * 1000UL;  // short beep every 10 min on low water
const unsigned long LOG_INTERVAL_MS       = 10UL * 60UL * 1000UL;  // EEPROM record every 10 min
const unsigned long ULTRA_TX_INTERVAL_MS  = 15UL * 60UL * 1000UL;  // ultrasound report every 15 min
const bool          ULTRA_TX_ENABLED      = true;
const float FRONT_ALERT_CM                = 60.0;

// ---------- Ultrasound FSK ----------
const unsigned int US_F0_HZ     = 18000;  // bit 0
const unsigned int US_F1_HZ     = 19000;  // bit 1
const unsigned int US_SYMBOL_MS = 40;
const uint8_t US_MAX_PAYLOAD    = 48;

// ---------- Runtime config (updated by bridge via CFG) ----------
struct Config {
  float soilMin = 35;       // start watering below this soil %
  float tMin = 15;          // deg C
  float tMax = 32;
  float hMin = 40;          // %RH
  float hMax = 85;
  float airMax = 400;       // MQ-135 raw value (uncalibrated)
  float scanMin = 5;        // minutes between sweeps
};

// ---------- EEPROM log ----------
const uint16_t EEPROM_MAGIC = 0x4C4D;
struct LogHeader {
  uint16_t magic;
  uint16_t tankMl;
  uint16_t head;    // next slot to write
  uint16_t count;   // records stored, max RECORD_SLOTS
};
struct LogRecord {
  uint16_t minutes;   // minutes since boot (wraps after ~45 days; no RTC on this board)
  int16_t tC10;       // temperature x10, -32768 = no reading
  uint8_t hum;        // %RH, 255 = no reading
  uint8_t s1;
  uint8_t s2;
  uint8_t alerts;
  uint16_t air;
  int16_t heightMm;   // plant height x10 (mm), -1 = no reading
  uint16_t tankMl;
};
const int RECORD_SLOTS = (EEPROM.length() - sizeof(LogHeader)) / sizeof(LogRecord);

Config cfg;
Servo scanServo;
DHT dht(PIN_DHT, DHT11);
LogHeader logHeader;

float tankMl = TANK_CAPACITY_ML;
unsigned long lastWaterMs = 0;
bool everWatered = false;
unsigned long lastScanMs = 0;
bool firstScanDone = false;
unsigned long lastReportMs = 0;
unsigned long lastDeterMs = 0;
unsigned long lastFrontMs = 0;
unsigned long lastLowBeepMs = 0;
bool lowBeepArmed = false;
unsigned long lastLogMs = 0;
unsigned long lastUltraMs = 0;
unsigned long motionCount = 0;
uint8_t prevAlerts = 0;
float lastHeightCm = -1;

// Latest report values, reused by the log and ultrasound payload.
float lastT = NAN;
float lastH = NAN;
int lastS1 = 0;
int lastS2 = 0;
int lastAir = 0;
uint8_t lastAlerts = 0;

char inBuf[160];
uint8_t inLen = 0;

const char* ALERT_NAMES[] = {"temp", "humidity", "air", "soil_dry_no_water", "probe_mismatch", "tank_low"};
const uint8_t ALERT_COUNT = 6;
const uint8_t ALERT_TANK_LOW_BIT = 5;

// ---------- Sensors ----------
float readDistanceCm(uint8_t trig, uint8_t echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);
  digitalWrite(trig, HIGH);
  delayMicroseconds(10);
  digitalWrite(trig, LOW);
  unsigned long us = pulseIn(echo, HIGH, 30000UL);
  if (us == 0) return -1;
  return us / 58.0;
}

int readSoilPct(uint8_t pin) {
  long sum = 0;
  for (uint8_t i = 0; i < 8; i++) {
    sum += analogRead(pin);
    delay(5);
  }
  long raw = sum / 8;
  long pct = map(raw, SOIL_RAW_DRY, SOIL_RAW_WET, 0, 100);
  return constrain(pct, 0, 100);
}

int readAirRaw() {
  long sum = 0;
  for (uint8_t i = 0; i < 10; i++) {
    sum += analogRead(PIN_AIR);
    delay(5);
  }
  return sum / 10;
}

// Sweeps the carriage across SCAN_START_DEG..SCAN_END_DEG and keeps the nearest echo,
// which is the top of the plant. Returns height in cm or -1 when nothing valid was seen.
float runScan() {
  float nearest = -1;
  scanServo.attach(PIN_SERVO);
  for (int deg = SCAN_START_DEG; deg <= SCAN_END_DEG; deg += SCAN_STEP_DEG) {
    scanServo.write(deg);
    delay(SCAN_SETTLE_MS);
    float d = readDistanceCm(PIN_SCAN_TRIG, PIN_SCAN_ECHO);
    if (d > 0 && d <= SCAN_MAX_CM && (nearest < 0 || d < nearest)) {
      nearest = d;
    }
  }
  scanServo.write(90);
  delay(300);
  scanServo.detach();
  if (nearest < 0) return -1;
  float h = SCAN_MOUNT_HEIGHT_CM - nearest;
  return h >= 0 ? h : -1;
}

// ---------- Actuators ----------
void deter(uint8_t beeps) {
  for (uint8_t i = 0; i < beeps; i++) {
    tone(PIN_BUZZER, 2500, 300);
    delay(400);
  }
}

void alertTone() {
  tone(PIN_BUZZER, 1000, 1000);
  delay(1100);
}

void runPump(unsigned long ms) {
  digitalWrite(PIN_PUMP, HIGH);
  delay(ms);
  digitalWrite(PIN_PUMP, LOW);
}

// ---------- Ultrasound FSK transmitter ----------
void usBit(uint8_t bit) {
  tone(PIN_BUZZER, bit ? US_F1_HZ : US_F0_HZ);
  delay(US_SYMBOL_MS);
  noTone(PIN_BUZZER);
}

void usByte(uint8_t value) {
  for (int8_t i = 7; i >= 0; i--) {
    usBit((value >> i) & 1);
  }
}

void sendUltrasoundFrame(const char* payload) {
  size_t len = strlen(payload);
  if (len == 0 || len > US_MAX_PAYLOAD) return;
  for (uint8_t i = 0; i < 8; i++) {
    usBit(i % 2 == 0 ? 1 : 0);  // preamble 1,0,1,0,1,0,1,0
  }
  usByte((uint8_t)len);
  uint8_t checksum = 0;
  for (size_t i = 0; i < len; i++) {
    usByte((uint8_t)payload[i]);
    checksum ^= (uint8_t)payload[i];
  }
  usByte(checksum);
  noTone(PIN_BUZZER);
}

// Compact payload: "T24.5 H60 S45,48 A120 W650 M3 L0" (about 30 bytes, about 10 s on air).
void buildUltraPayload(char* out, size_t outSize) {
  char tbuf[10];
  char hbuf[10];
  if (isnan(lastT)) strcpy(tbuf, "-");
  else dtostrf(lastT, 0, 1, tbuf);
  if (isnan(lastH)) strcpy(hbuf, "-");
  else dtostrf(lastH, 0, 0, hbuf);
  snprintf(out, outSize, "T%s H%s S%d,%d A%d W%d M%lu L%u",
           tbuf, hbuf, lastS1, lastS2, lastAir, (int)tankMl, motionCount, (unsigned int)lastAlerts);
}

void transmitUltrasound() {
  char payload[US_MAX_PAYLOAD + 1];
  buildUltraPayload(payload, sizeof(payload));
  sendUltrasoundFrame(payload);
  Serial.print(F("{\"evt\":\"ultra_tx\",\"msg\":\""));
  Serial.print(payload);
  Serial.println(F("\"}"));
}

// ---------- EEPROM log ----------
void loadLog() {
  EEPROM.get(0, logHeader);
  if (logHeader.magic != EEPROM_MAGIC || logHeader.head >= RECORD_SLOTS || logHeader.count > RECORD_SLOTS) {
    logHeader.magic = EEPROM_MAGIC;
    logHeader.tankMl = (uint16_t)TANK_CAPACITY_ML;
    logHeader.head = 0;
    logHeader.count = 0;
    EEPROM.put(0, logHeader);
  }
  tankMl = logHeader.tankMl;
}

void saveTank() {
  logHeader.tankMl = (uint16_t)tankMl;
  EEPROM.put(0, logHeader);
}

void appendRecord() {
  LogRecord rec;
  rec.minutes = (uint16_t)(millis() / 60000UL);
  rec.tC10 = isnan(lastT) ? (int16_t)-32768 : (int16_t)lround(lastT * 10);
  rec.hum = isnan(lastH) ? 255 : (uint8_t)lround(lastH);
  rec.s1 = (uint8_t)lastS1;
  rec.s2 = (uint8_t)lastS2;
  rec.alerts = lastAlerts;
  rec.air = (uint16_t)lastAir;
  rec.heightMm = lastHeightCm < 0 ? (int16_t)-1 : (int16_t)lround(lastHeightCm * 10);
  rec.tankMl = (uint16_t)tankMl;

  int addr = sizeof(LogHeader) + logHeader.head * sizeof(LogRecord);
  EEPROM.put(addr, rec);
  logHeader.head = (logHeader.head + 1) % RECORD_SLOTS;
  if (logHeader.count < RECORD_SLOTS) logHeader.count++;
  saveTank();
}

void dumpLog() {
  uint16_t start = logHeader.count < RECORD_SLOTS ? 0 : logHeader.head;
  for (uint16_t i = 0; i < logHeader.count; i++) {
    uint16_t slot = (start + i) % RECORD_SLOTS;
    LogRecord rec;
    EEPROM.get(sizeof(LogHeader) + slot * sizeof(LogRecord), rec);
    Serial.print(F("{\"evt\":\"log\",\"m\":")); Serial.print(rec.minutes);
    Serial.print(F(",\"t\":")); Serial.print(rec.tC10 / 10.0, 1);
    Serial.print(F(",\"h\":")); Serial.print(rec.hum);
    Serial.print(F(",\"s1\":")); Serial.print(rec.s1);
    Serial.print(F(",\"s2\":")); Serial.print(rec.s2);
    Serial.print(F(",\"air\":")); Serial.print(rec.air);
    Serial.print(F(",\"height\":")); Serial.print(rec.heightMm / 10.0, 1);
    Serial.print(F(",\"tank\":")); Serial.print(rec.tankMl);
    Serial.print(F(",\"alerts\":")); Serial.print(rec.alerts);
    Serial.println(F("}"));
  }
  Serial.println(F("{\"evt\":\"log_end\"}"));
}

void clearLog() {
  logHeader.head = 0;
  logHeader.count = 0;
  EEPROM.put(0, logHeader);
}

// ---------- Output ----------
void printNum(float v, uint8_t dec) {
  if (isnan(v)) Serial.print(F("null"));
  else Serial.print(v, dec);
}

void emitEvent(const char* msg) {
  Serial.print(F("{\"evt\":\"alert\",\"msg\":\""));
  Serial.print(msg);
  Serial.println(F("\"}"));
}

// ---------- Config and commands ----------
void applyConfig(char* line) {
  char* tok = strtok(line, " ");  // skip "CFG"
  while ((tok = strtok(NULL, " ")) != NULL) {
    char* eq = strchr(tok, '=');
    if (!eq) continue;
    *eq = 0;
    float v = atof(eq + 1);
    if (!strcmp(tok, "soilMin")) cfg.soilMin = v;
    else if (!strcmp(tok, "tMin")) cfg.tMin = v;
    else if (!strcmp(tok, "tMax")) cfg.tMax = v;
    else if (!strcmp(tok, "hMin")) cfg.hMin = v;
    else if (!strcmp(tok, "hMax")) cfg.hMax = v;
    else if (!strcmp(tok, "airMax")) cfg.airMax = v;
    else if (!strcmp(tok, "scanMin") && v >= 1) cfg.scanMin = v;
  }
}

void handleLine(char* line) {
  if (!strncmp(line, "CFG", 3)) {
    applyConfig(line);
    Serial.println(F("{\"evt\":\"ack\",\"msg\":\"cfg\"}"));
  } else if (!strcmp(line, "REFILL")) {
    tankMl = TANK_CAPACITY_ML;
    saveTank();
    lowBeepArmed = false;
    Serial.println(F("{\"evt\":\"ack\",\"msg\":\"refill\"}"));
  } else if (!strncmp(line, "PUMP ", 5)) {
    unsigned long ms = strtoul(line + 5, NULL, 10);
    if (ms > 0 && ms <= 10000UL) runPump(ms);
    Serial.println(F("{\"evt\":\"ack\",\"msg\":\"pump\"}"));
  } else if (!strcmp(line, "SCAN")) {
    lastScanMs = 0;
    firstScanDone = false;
  } else if (!strcmp(line, "LOG")) {
    dumpLog();
  } else if (!strcmp(line, "CLEARLOG")) {
    clearLog();
    Serial.println(F("{\"evt\":\"ack\",\"msg\":\"clearlog\"}"));
  } else if (!strcmp(line, "TX")) {
    transmitUltrasound();
  }
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (inLen > 0) {
        inBuf[inLen] = 0;
        handleLine(inBuf);
        inLen = 0;
      }
    } else if (inLen < sizeof(inBuf) - 1) {
      inBuf[inLen++] = c;
    }
  }
}

// ---------- Watering ----------
void maybeWater(int soilAvg, unsigned long now) {
  if (soilAvg >= cfg.soilMin) return;
  if (tankMl < SHOT_ML) return;
  if (everWatered && now - lastWaterMs < WATER_COOLDOWN_MS) return;
  runPump((unsigned long)(SHOT_ML / PUMP_ML_PER_SEC * 1000.0));
  tankMl -= SHOT_ML;
  saveTank();
  lastWaterMs = now;
  everWatered = true;
}

// ---------- Indicators ----------
void updateLeds(unsigned long now) {
  bool otherAlert = (prevAlerts & ~(1 << ALERT_TANK_LOW_BIT)) != 0;
  bool empty = tankMl < SHOT_ML;
  bool low = tankMl < LOW_WATER_ML;
  bool blinkOn = ((now / 500UL) % 2UL) == 0;

  if (otherAlert || empty) {
    digitalWrite(PIN_LED_RED, HIGH);
    digitalWrite(PIN_LED_GREEN, LOW);
  } else if (low) {
    digitalWrite(PIN_LED_RED, blinkOn ? HIGH : LOW);
    digitalWrite(PIN_LED_GREEN, LOW);
  } else {
    digitalWrite(PIN_LED_RED, LOW);
    digitalWrite(PIN_LED_GREEN, HIGH);
  }
}

// Short beep every LOW_BEEP_INTERVAL_MS while the tank is below LOW_WATER_ML.
void lowWaterBeep(unsigned long now) {
  if (tankMl >= LOW_WATER_ML) {
    lowBeepArmed = false;
    return;
  }
  if (lowBeepArmed && now - lastLowBeepMs < LOW_BEEP_INTERVAL_MS) return;
  lastLowBeepMs = now;
  lowBeepArmed = true;
  tone(PIN_BUZZER, 2000, 200);
}

// ---------- Report ----------
void report(unsigned long now) {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  int s1 = readSoilPct(PIN_SOIL1);
  int s2 = readSoilPct(PIN_SOIL2);
  int soilAvg = (s1 + s2) / 2;
  int air = readAirRaw();

  maybeWater(soilAvg, now);

  uint8_t alerts = 0;
  if (!isnan(t) && (t < cfg.tMin || t > cfg.tMax)) alerts |= 1 << 0;
  if (!isnan(h) && (h < cfg.hMin || h > cfg.hMax)) alerts |= 1 << 1;
  if (air > cfg.airMax) alerts |= 1 << 2;
  if (soilAvg < cfg.soilMin && tankMl < SHOT_ML) alerts |= 1 << 3;
  if (abs(s1 - s2) > 30) alerts |= 1 << 4;
  if (tankMl < SHOT_ML) alerts |= 1 << ALERT_TANK_LOW_BIT;

  uint8_t fresh = alerts & ~prevAlerts;
  for (uint8_t i = 0; i < ALERT_COUNT; i++) {
    if (fresh & (1 << i)) emitEvent(ALERT_NAMES[i]);
  }
  if (fresh) alertTone();
  prevAlerts = alerts;

  lastT = t;
  lastH = h;
  lastS1 = s1;
  lastS2 = s2;
  lastAir = air;
  lastAlerts = alerts;

  Serial.print(F("{\"t\":"));
  printNum(t, 1);
  Serial.print(F(",\"h\":"));
  printNum(h, 0);
  Serial.print(F(",\"s1\":")); Serial.print(s1);
  Serial.print(F(",\"s2\":")); Serial.print(s2);
  Serial.print(F(",\"air\":")); Serial.print(air);
  Serial.print(F(",\"height\":")); printNum(lastHeightCm, 1);
  Serial.print(F(",\"motion\":")); Serial.print(motionCount);
  Serial.print(F(",\"tank\":")); Serial.print((int)tankMl);
  Serial.print(F(",\"alerts\":")); Serial.print(alerts);
  Serial.println(F("}"));
}

void setup() {
  Serial.begin(9600);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_SCAN_TRIG, OUTPUT);
  pinMode(PIN_SCAN_ECHO, INPUT);
  pinMode(PIN_FRONT_TRIG, OUTPUT);
  pinMode(PIN_FRONT_ECHO, INPUT);
  pinMode(PIN_PUMP, OUTPUT);
  digitalWrite(PIN_PUMP, LOW);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);
  dht.begin();
  loadLog();
  Serial.println(F("{\"evt\":\"boot\"}"));
}

void loop() {
  readSerial();
  unsigned long now = millis();

  // Motion: deter animals, count events
  if (digitalRead(PIN_PIR) == HIGH && now - lastDeterMs > DETER_COOLDOWN_MS) {
    motionCount++;
    lastDeterMs = now;
    deter(3);
  }

  // Fixed forward sensor: close animal presence
  if (now - lastFrontMs >= 500) {
    lastFrontMs = now;
    float d = readDistanceCm(PIN_FRONT_TRIG, PIN_FRONT_ECHO);
    if (d > 0 && d < FRONT_ALERT_CM && now - lastDeterMs > DETER_COOLDOWN_MS) {
      lastDeterMs = now;
      deter(2);
    }
  }

  // Plant height sweep, interval set by cfg.scanMin (default 5 minutes)
  unsigned long scanIntervalMs = (unsigned long)(cfg.scanMin * 60000.0);
  if (!firstScanDone || now - lastScanMs >= scanIntervalMs) {
    lastHeightCm = runScan();
    lastScanMs = millis();
    firstScanDone = true;
  }

  if (now - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = now;
    report(now);
  }

  if (now - lastLogMs >= LOG_INTERVAL_MS) {
    lastLogMs = now;
    appendRecord();
  }

  if (ULTRA_TX_ENABLED && now - lastUltraMs >= ULTRA_TX_INTERVAL_MS) {
    lastUltraMs = now;
    transmitUltrasound();
  }

  updateLeds(now);
  lowWaterBeep(now);
}
