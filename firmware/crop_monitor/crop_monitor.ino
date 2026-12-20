// Offline crop monitor for Arduino Uno - no extra ICs required.
//
// The button board is used without a potentiometer. K3/K4 browse or adjust,
// and K5 is short-press OK/SAVE or long-press CANCEL. K2, K6, K7, and K8
// remain unused.
//
// K1 toggles ON/OFF. K3 BACK/DECREASE, K4 NEXT/INCREASE, K5 OK/SAVE/CANCEL.
// A buzzer uses the previously unused A1 pin. One finder LED remains ON for
// 15 seconds, OFF for 5 seconds, then repeats.
// Without an RTC or light sensor, the Uno cannot know actual night; the finder
// pattern therefore runs continuously. It is easy to disable with the constant
// FINDER_ENABLED below.
//
// Libraries: Adafruit DHT sensor library, Adafruit Unified Sensor.
// Built-in: Servo and EEPROM.

#include <Servo.h>
#include <DHT.h>
#include <EEPROM.h>
#include <math.h>
#include <string.h>

// ---------- Direct Uno pins ----------
const uint8_t PIN_DHT        = 2;   // DHT11 DATA
const uint8_t PIN_PIR        = 3;   // PIR OUT
const uint8_t PIN_SCAN_TRIG  = 4;   // moving HC-SR04: plant height
const uint8_t PIN_SCAN_ECHO  = 5;
const uint8_t PIN_FRONT_TRIG = 6;   // fixed lower HC-SR04: plant/soil distance
const uint8_t PIN_FRONT_ECHO = 7;
const uint8_t PIN_PUMP       = 8;   // pump MOSFET/relay, HIGH = on
const uint8_t PIN_SERVO      = 9;   // SG90 yellow signal
const uint8_t PIN_FINDER     = A4;  // single finder LED output
const uint8_t PIN_K3         = 11;  // K3 back/decrease
const uint8_t PIN_K4         = 12;  // K4 next/increase
const uint8_t PIN_K5         = 13;  // K5 OK/save
const uint8_t PIN_SOIL1      = A0;
const uint8_t PIN_BUZZER     = A1;  // active buzzer or piezo
const uint8_t PIN_AIR        = A2;
const uint8_t PIN_ON         = 10;  // K1; moved off D0 for ESP8266 serial
const uint8_t PIN_OFF        = A5;  // K2; unused, retained as spare input

const bool FINDER_ENABLED = true;

// ---------- Build calibration ----------
const int SOIL_RAW_DRY = 800;
const int SOIL_RAW_WET = 350;
const float PUMP_ML_PER_SEC = 25.0;
const float TANK_CAPACITY_ML = 650.0;
const float SHOT_ML = 150.0;
const float SCAN_MAX_CM = 150.0;
const float MIN_SAFE_CROP_DISTANCE_CM = 10.0;
const unsigned long WATER_COOLDOWN_MS = 20UL * 60UL * 1000UL;
const unsigned long SENSOR_INTERVAL_MS = 2000UL;
const unsigned long REPORT_INTERVAL_MS = 10000UL;
const unsigned long BUTTON_INTERVAL_MS = 30UL;
const unsigned long FINDER_PERIOD_MS = 40000UL;
const unsigned long FINDER_ON_MS = 15000UL;
const unsigned long FINDER_OFF_MS = 5000UL;

// ---------- Crop presets; selected with K3/K4 ----------
struct CropPreset {
  const char *name;
  uint8_t soilMin;
  int8_t tempMin;
  int8_t tempMax;
  uint8_t humMin;
  uint8_t humMax;
};

const CropPreset CROPS[12] = {
  {"CUSTOM", 35, 15, 32, 40, 85},
  {"TOMATO", 45, 18, 30, 50, 80},
  {"PEPPER", 40, 18, 30, 45, 80},
  {"CUCUMBER", 55, 18, 30, 60, 90},
  {"LETTUCE", 40, 10, 24, 50, 80},
  {"SPINACH", 40, 10, 24, 50, 80},
  {"BASIL", 45, 18, 30, 45, 80},
  {"MINT", 50, 15, 28, 50, 85},
  {"STRAWBERRY", 45, 15, 26, 55, 85},
  {"BEAN", 45, 18, 30, 50, 80},
  {"RADISH", 40, 10, 24, 45, 75},
  {"MARIGOLD", 35, 18, 30, 40, 75}
};
const uint8_t CROP_COUNT = 12;

struct Settings {
  uint16_t magic;
  uint8_t crop;
  uint16_t targetHeightCm;
  float soilReferenceCm;
  float customSoilMin;
  float customTempMin;
  float customTempMax;
  float customHumMin;
  float customHumMax;
};
const uint16_t SETTINGS_MAGIC = 0x4354; // calibration storage layout revision
Settings settings;

const uint8_t CAL_SLOTS = 8;
struct CalSlot {
  uint8_t valid;
  uint8_t crop;
  uint16_t servoAngle;
  float rowDistanceCm;
  float sideDistanceCm;
  float topDistanceCm;
  float heightCm;
};
CalSlot calSlots[CAL_SLOTS];
const int CAL_BASE = sizeof(Settings);
const int TANK_ADDR = CAL_BASE + sizeof(calSlots);

// ---------- Runtime ----------
Servo scanServo;
DHT dht(PIN_DHT, DHT11);
bool poweredOn = false;
float tankMl = TANK_CAPACITY_ML;
float lastHeightCm = -1;
float lastPlantDistanceCm = -1;
float lastT = NAN;
float lastH = NAN;
int lastS1 = 0;
int lastS2 = 0;
int lastAir = 0;
uint8_t lastAlerts = 0;
bool refillSuspected = false;
bool everWatered = false;
unsigned long lastWaterMs = 0;
unsigned long lastSensorMs = 0;
unsigned long lastReportMs = 0;
unsigned long lastFinderCycleMs = 0;
unsigned long lastMotionMs = 0;
unsigned long motionCount = 0;
unsigned long buzzerNextMs = 0;
uint8_t buzzerRemaining = 0;
bool buzzerOn = false;

// ---------- Phone-guided calibration ----------
enum CalState : uint8_t { CAL_IDLE, CAL_SELECT, CAL_ROW, CAL_SIDE, CAL_TOP, CAL_REVIEW, CAL_SAVED, CAL_CANCELLED, CAL_ERROR };
CalState calState = CAL_IDLE;
uint8_t calCount = 0;
uint8_t calIndex = 0;
uint8_t calCrop = 0;
uint16_t calServoAngle = 90;
float calRowDistanceCm = -1;
float calSideDistanceCm = -1;
float calTopDistanceCm = -1;
float calHeightCm = -1;

// ---------- UI ----------
enum UiMode : uint8_t { UI_OFF, UI_RUN, UI_CHOOSE_CROP, UI_CHOOSE_HEIGHT, UI_SAVED };
UiMode uiMode = UI_OFF;
uint8_t oldButtons = 0x3F;

uint8_t buttonMask() {
  uint8_t m = 0;
  if (digitalRead(PIN_ON) == LOW) m |= 1 << 0;
  if (digitalRead(PIN_OFF) == LOW) m |= 1 << 1;
  if (digitalRead(PIN_K3) == LOW) m |= 1 << 2;
  if (digitalRead(PIN_K4) == LOW) m |= 1 << 3;
  if (digitalRead(PIN_K5) == LOW) m |= 1 << 4;
  return m;
}

bool newPress(uint8_t mask, uint8_t bit) {
  return (mask & (1 << bit)) && !(oldButtons & (1 << bit));
}

void loadSettings() {
  EEPROM.get(0, settings);
  if (settings.magic != SETTINGS_MAGIC || settings.crop >= CROP_COUNT ||
      settings.targetHeightCm < 10 || settings.targetHeightCm > 150) {
    settings.magic = SETTINGS_MAGIC;
    settings.crop = 0;
    settings.targetHeightCm = 30;
    settings.soilReferenceCm = -1;
    settings.customSoilMin = 35;
    settings.customTempMin = 15;
    settings.customTempMax = 32;
    settings.customHumMin = 40;
    settings.customHumMax = 85;
    EEPROM.put(0, settings);
  }
}

void loadCalSlots() {
  EEPROM.get(CAL_BASE, calSlots);
  for (uint8_t i = 0; i < CAL_SLOTS; i++) {
    if (calSlots[i].valid != 1 || calSlots[i].crop >= CROP_COUNT ||
        calSlots[i].servoAngle > 180 || calSlots[i].rowDistanceCm < 0 ||
        calSlots[i].topDistanceCm < 0) calSlots[i].valid = 0;
  }
}

void saveCalSlots() { EEPROM.put(CAL_BASE, calSlots); }

void saveSettings() {
  EEPROM.put(0, settings);
}

void loadTank() {
  uint16_t stored;
  EEPROM.get(TANK_ADDR, stored);
  if (stored > TANK_CAPACITY_ML) stored = TANK_CAPACITY_ML;
  tankMl = stored;
}

void saveTank() {
  uint16_t stored = (uint16_t)constrain((int)tankMl, 0, (int)TANK_CAPACITY_ML);
  EEPROM.put(TANK_ADDR, stored);
}

// ---------- Sensors ----------
float readDistanceCm(uint8_t trig, uint8_t echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);
  digitalWrite(trig, HIGH);
  delayMicroseconds(10);
  digitalWrite(trig, LOW);
  unsigned long us = pulseIn(echo, HIGH, 30000UL);
  return us ? us / 58.0 : -1;
}

void requestBeeps(uint8_t count) {
  if (!poweredOn || count == 0) return;
  if (buzzerRemaining < count) buzzerRemaining = count;
  if (!buzzerNextMs) buzzerNextMs = millis();
}

void buzzerTick() {
  if (!poweredOn || buzzerRemaining == 0) {
    noTone(PIN_BUZZER);
    buzzerOn = false;
    buzzerNextMs = 0;
    return;
  }
  unsigned long now = millis();
  if (now < buzzerNextMs) return;
  if (!buzzerOn) {
    tone(PIN_BUZZER, 2400);
    buzzerOn = true;
    buzzerNextMs = now + 90;
  } else {
    noTone(PIN_BUZZER);
    buzzerOn = false;
    buzzerRemaining--;
    buzzerNextMs = now + (buzzerRemaining ? 110 : 0);
  }
}

int readSoilPct(uint8_t pin) {
  long sum = 0;
  for (uint8_t i = 0; i < 8; i++) {
    sum += analogRead(pin);
    delay(3);
  }
  return constrain(map(sum / 8, SOIL_RAW_DRY, SOIL_RAW_WET, 0, 100), 0, 100);
}

int readAirRaw() {
  long sum = 0;
  for (uint8_t i = 0; i < 8; i++) {
    sum += analogRead(PIN_AIR);
    delay(3);
  }
  return sum / 8;
}

// Moving ultrasonic sensor: scans the plant top.
float scanPlantHeight() {
  float nearest = -1;
  scanServo.attach(PIN_SERVO);
  for (int deg = 0; deg <= 180; deg += 15) {
    scanServo.write(deg);
    delay(180);
    float d = readDistanceCm(PIN_SCAN_TRIG, PIN_SCAN_ECHO);
    if (d > 0 && d <= SCAN_MAX_CM && (nearest < 0 || d < nearest)) nearest = d;
  }
  scanServo.write(90);
  delay(250);
  scanServo.detach();
  if (nearest < 0) return -1;
  float reference = settings.soilReferenceCm > 0 ? settings.soilReferenceCm : 60.0;
  float height = reference - nearest;
  return height >= 0 ? height : -1;
}

void calibrateUltrasound() {
  // Lower fixed sensor points at the soil/plant reference surface.
  float reference = readDistanceCm(PIN_FRONT_TRIG, PIN_FRONT_ECHO);
  if (reference > 0 && reference <= SCAN_MAX_CM) settings.soilReferenceCm = reference;
  lastPlantDistanceCm = reference;
  lastHeightCm = scanPlantHeight();
}

// ---------- Pump ----------
float activeSoilMin();
float activeTempMin();
float activeTempMax();
float activeHumMin();
float activeHumMax();

void runPump(unsigned long ms) {
  digitalWrite(PIN_PUMP, HIGH);
  delay(ms);
  digitalWrite(PIN_PUMP, LOW);
}

void waterOnce() {
  if (!poweredOn || tankMl < SHOT_ML) return;
  runPump((unsigned long)(SHOT_ML / PUMP_ML_PER_SEC * 1000.0));
  tankMl -= SHOT_ML;
  saveTank();
  lastWaterMs = millis();
  everWatered = true;
}

bool waterFailed(int beforeSoil, int afterSoil) {
  return beforeSoil < activeSoilMin() && afterSoil < beforeSoil + 3;
}

float activeSoilMin() { return settings.crop == 0 ? settings.customSoilMin : CROPS[settings.crop].soilMin; }
float activeTempMin() { return settings.crop == 0 ? settings.customTempMin : CROPS[settings.crop].tempMin; }
float activeTempMax() { return settings.crop == 0 ? settings.customTempMax : CROPS[settings.crop].tempMax; }
float activeHumMin() { return settings.crop == 0 ? settings.customHumMin : CROPS[settings.crop].humMin; }
float activeHumMax() { return settings.crop == 0 ? settings.customHumMax : CROPS[settings.crop].humMax; }

uint8_t alertMask() {
  uint8_t a = 0;
  int soilAvg = lastS1; // one installed soil sensor; A1 is the buzzer output
  if (!isnan(lastT) && (lastT < activeTempMin() || lastT > activeTempMax())) a |= 1;
  if (!isnan(lastH) && (lastH < activeHumMin() || lastH > activeHumMax())) a |= 2;
  if (lastAir > 400) a |= 4;
  if (soilAvg < activeSoilMin() && tankMl < SHOT_ML) a |= 8;
  if (lastPlantDistanceCm > 0 && lastPlantDistanceCm < MIN_SAFE_CROP_DISTANCE_CM) a |= 16;
  // No second soil probe is installed, so the probe-mismatch alert is disabled.
  if (tankMl < SHOT_ML) a |= 32;
  if (refillSuspected) a |= 64;
  if (lastPlantDistanceCm < 0) a |= 128;
  return a;
}

uint8_t cropFromName(const char *name) {
  for (uint8_t i = 0; i < CROP_COUNT; i++) if (!strcmp(name, CROPS[i].name)) return i;
  return 0;
}

const char *calStateName() {
  switch (calState) {
    case CAL_SELECT: return "SELECT";
    case CAL_ROW: return "ROW";
    case CAL_SIDE: return "SIDE";
    case CAL_TOP: return "TOP";
    case CAL_REVIEW: return "REVIEW";
    case CAL_SAVED: return "SAVED";
    case CAL_CANCELLED: return "CANCELLED";
    case CAL_ERROR: return "ERROR";
    default: return "IDLE";
  }
}

void calibrationMove(int delta) {
  calServoAngle = constrain((int)calServoAngle + delta, 0, 180);
  scanServo.attach(PIN_SERVO);
  scanServo.write(calServoAngle);
  delay(120);
  calState = CAL_SIDE;
}

void calibrationCaptureRow() {
  float value = readDistanceCm(PIN_FRONT_TRIG, PIN_FRONT_ECHO);
  if (value <= 0 || value > SCAN_MAX_CM) { calState = CAL_ERROR; return; }
  calRowDistanceCm = value;
  calState = CAL_SIDE;
}

void calibrationCaptureMoving(bool top) {
  float value = readDistanceCm(PIN_SCAN_TRIG, PIN_SCAN_ECHO);
  if (value <= 0 || value > SCAN_MAX_CM) { calState = CAL_ERROR; return; }
  if (top) {
    calTopDistanceCm = value;
    calHeightCm = calRowDistanceCm > value ? calRowDistanceCm - value : 0;
    calState = CAL_REVIEW;
  } else {
    calSideDistanceCm = value;
    calState = CAL_TOP;
  }
}

void calibrationSave() {
  if (calIndex >= CAL_SLOTS || calRowDistanceCm < 0 || calSideDistanceCm < 0 || calTopDistanceCm < 0) {
    calState = CAL_ERROR;
    return;
  }
  calSlots[calIndex].valid = 1;
  calSlots[calIndex].crop = calCrop;
  calSlots[calIndex].servoAngle = calServoAngle;
  calSlots[calIndex].rowDistanceCm = calRowDistanceCm;
  calSlots[calIndex].sideDistanceCm = calSideDistanceCm;
  calSlots[calIndex].topDistanceCm = calTopDistanceCm;
  calSlots[calIndex].heightCm = calHeightCm;
  settings.crop = calCrop;
  settings.soilReferenceCm = calRowDistanceCm;
  settings.targetHeightCm = constrain((int)(calHeightCm + 0.5), 10, 150);
  saveCalSlots();
  saveSettings();
  scanServo.detach();
  calState = CAL_SAVED;
}

void handleCalibrationCommand(char *line) {
  char *action = strtok(line, " ");
  action = strtok(NULL, " ");
  if (!action) return;
  if (!strcmp(action, "START")) {
    char *countToken = strtok(NULL, " ");
    char *indexToken = strtok(NULL, " ");
    if (!countToken || !indexToken) { calState = CAL_ERROR; return; }
    calCount = constrain(atoi(countToken), 1, CAL_SLOTS);
    calIndex = constrain(atoi(indexToken), 0, CAL_SLOTS - 1);
    char *cropName = strtok(NULL, " ");
    calCrop = cropName ? cropFromName(cropName) : settings.crop;
    calServoAngle = 90;
    calRowDistanceCm = calSideDistanceCm = calTopDistanceCm = calHeightCm = -1;
    calState = CAL_SELECT;
    poweredOn = true;
  } else if (!strcmp(action, "ROW")) calibrationCaptureRow();
  else if (!strcmp(action, "MOVE")) {
    char *deltaToken = strtok(NULL, " ");
    if (!deltaToken) { calState = CAL_ERROR; return; }
    calibrationMove(atoi(deltaToken));
  }
  else if (!strcmp(action, "SIDE")) calibrationCaptureMoving(false);
  else if (!strcmp(action, "TOP")) calibrationCaptureMoving(true);
  else if (!strcmp(action, "SAVE")) calibrationSave();
  else if (!strcmp(action, "CANCEL")) { scanServo.detach(); calState = CAL_CANCELLED; }
}

const char *uiModeName() {
  if (calState != CAL_IDLE && calState != CAL_CANCELLED && calState != CAL_SAVED) return "CAL";
  if (uiMode == UI_CHOOSE_CROP) return "EDIT_CROP";
  if (uiMode == UI_CHOOSE_HEIGHT) return "EDIT_HEIGHT";
  if (uiMode == UI_SAVED) return "SAVED";
  if (uiMode == UI_RUN) return "RUN";
  return "OFF";
}

// ---------- Finder light ----------
void finderTick() {
  if (!FINDER_ENABLED || !poweredOn) {
    digitalWrite(PIN_FINDER, LOW);
    return;
  }
  unsigned long now = millis();
  unsigned long phase = (now - lastFinderCycleMs) % FINDER_PERIOD_MS;
  // 15 seconds ON, 5 seconds OFF, 15 seconds ON, 5 seconds OFF.
  bool on = phase < FINDER_ON_MS ||
            (phase >= FINDER_ON_MS + FINDER_OFF_MS &&
             phase < FINDER_ON_MS + FINDER_OFF_MS + FINDER_ON_MS);
  digitalWrite(PIN_FINDER, on ? HIGH : LOW);
}

// ---------- User interface ----------
void handleButtons() {
  static unsigned long lastRead = 0;
  static unsigned long k5DownAt = 0;
  static bool k5LongHandled = false;
  unsigned long now = millis();
  if (now - lastRead < BUTTON_INTERVAL_MS) return;
  lastRead = now;

  uint8_t buttons = buttonMask();
  if (newPress(buttons, 0)) {
    poweredOn = !poweredOn;
    if (poweredOn) {
      uiMode = UI_RUN;
    } else {
      uiMode = UI_OFF;
      digitalWrite(PIN_PUMP, LOW);
      digitalWrite(PIN_FINDER, LOW);
    }
  }
  if (newPress(buttons, 2)) {
    if (uiMode == UI_RUN) {
      uiMode = UI_CHOOSE_CROP;
    } else if (uiMode == UI_CHOOSE_CROP) {
      settings.crop = settings.crop == 0 ? CROP_COUNT - 1 : settings.crop - 1;
    } else if (uiMode == UI_CHOOSE_HEIGHT) {
      settings.targetHeightCm = max(10, (int)settings.targetHeightCm - 5);
    }
  }
  if (newPress(buttons, 3)) {
    if (uiMode == UI_RUN) {
      uiMode = UI_CHOOSE_CROP;
    } else if (uiMode == UI_CHOOSE_CROP) {
      settings.crop = (settings.crop + 1) % CROP_COUNT;
    } else if (uiMode == UI_CHOOSE_HEIGHT) {
      settings.targetHeightCm = min(150, (int)settings.targetHeightCm + 5);
    } else if (uiMode == UI_SAVED) {
      uiMode = UI_RUN;
    }
  }
  bool k5Down = buttons & (1 << 4);
  bool k5WasDown = oldButtons & (1 << 4);
  if (k5Down && !k5WasDown) {
    k5DownAt = now;
    k5LongHandled = false;
  }
  if (k5Down && !k5LongHandled && now - k5DownAt >= 900UL) {
    if (uiMode == UI_CHOOSE_CROP || uiMode == UI_CHOOSE_HEIGHT || uiMode == UI_SAVED) {
      loadSettings();
      uiMode = UI_RUN;
    }
    k5LongHandled = true;
  }
  if (!k5Down && k5WasDown && !k5LongHandled) {
    if (uiMode == UI_CHOOSE_CROP) {
      uiMode = UI_CHOOSE_HEIGHT;
    } else if (uiMode == UI_CHOOSE_HEIGHT) {
      calibrateUltrasound();
      saveSettings();
      uiMode = UI_SAVED;
    }
  }
  oldButtons = buttons;
}

// ---------- Offline diagnostics ----------
void report() {
  Serial.print(F("{\"crop\":\"")); Serial.print(CROPS[settings.crop].name);
  Serial.print(F("\",\"heightTarget\":")); Serial.print(settings.targetHeightCm);
  Serial.print(F(",\"t\":")); if (isnan(lastT)) Serial.print(F("null")); else Serial.print(lastT, 1);
  Serial.print(F(",\"h\":")); if (isnan(lastH)) Serial.print(F("null")); else Serial.print(lastH, 0);
  Serial.print(F(",\"s1\":")); Serial.print(lastS1);
  Serial.print(F(",\"s2\":")); Serial.print(lastS2);
  Serial.print(F(",\"air\":")); Serial.print(lastAir);
  Serial.print(F(",\"plantHeight\":")); if (lastHeightCm < 0) Serial.print(F("null")); else Serial.print(lastHeightCm, 1);
  Serial.print(F(",\"plantDistance\":")); if (lastPlantDistanceCm < 0) Serial.print(F("null")); else Serial.print(lastPlantDistanceCm, 1);
  Serial.print(F(",\"tank\":")); Serial.print(tankMl, 0);
  Serial.print(F(",\"alerts\":")); Serial.print(lastAlerts);
  Serial.print(F(",\"ui\":\"")); Serial.print(uiModeName()); Serial.print(F("\""));
  Serial.print(F(",\"editValue\":"));
  if (uiMode == UI_CHOOSE_CROP) Serial.print(settings.crop);
  else Serial.print(settings.targetHeightCm);
  Serial.print(F(",\"calState\":\"")); Serial.print(calStateName()); Serial.print(F("\""));
  Serial.print(F(",\"calIndex\":")); Serial.print(calIndex);
  Serial.print(F(",\"calCount\":")); Serial.print(calCount);
  Serial.print(F(",\"calCrop\":\"")); Serial.print(CROPS[calCrop].name); Serial.print(F("\""));
  Serial.print(F(",\"calAngle\":")); Serial.print(calServoAngle);
  Serial.print(F(",\"calRow\":")); if (calRowDistanceCm < 0) Serial.print(F("null")); else Serial.print(calRowDistanceCm, 1);
  Serial.print(F(",\"calSide\":")); if (calSideDistanceCm < 0) Serial.print(F("null")); else Serial.print(calSideDistanceCm, 1);
  Serial.print(F(",\"calTop\":")); if (calTopDistanceCm < 0) Serial.print(F("null")); else Serial.print(calTopDistanceCm, 1);
  Serial.print(F(",\"calHeight\":")); if (calHeightCm < 0) Serial.print(F("null")); else Serial.print(calHeightCm, 1);
  Serial.println(F("}"));
}

void sample() {
  lastT = dht.readTemperature();
  lastH = dht.readHumidity();
  lastS1 = readSoilPct(PIN_SOIL1);
  lastS2 = lastS1; // mirror for compatibility; no second soil sensor is installed
  lastAir = readAirRaw();
  lastPlantDistanceCm = readDistanceCm(PIN_FRONT_TRIG, PIN_FRONT_ECHO);
  lastHeightCm = (calState == CAL_IDLE || calState == CAL_SAVED || calState == CAL_CANCELLED)
                   ? scanPlantHeight() : -1;
  if (lastHeightCm >= 0) requestBeeps(2); // two short beeps: moving sensor sees crop
  if (lastPlantDistanceCm > 0 && lastPlantDistanceCm < MIN_SAFE_CROP_DISTANCE_CM) requestBeeps(3); // three: crop too close
  int beforeSoil = (lastS1 + lastS2) / 2;

  if (poweredOn && uiMode == UI_RUN && beforeSoil < activeSoilMin() && tankMl >= SHOT_ML &&
      (!everWatered || millis() - lastWaterMs >= WATER_COOLDOWN_MS)) {
    waterOnce();
    delay(1500);
    int afterSoil = readSoilPct(PIN_SOIL1);
    refillSuspected = waterFailed(beforeSoil, afterSoil);
  }
  lastAlerts = alertMask();
}

void applyRemoteConfig(char *line) {
  char *token = strtok(line, " ");
  while ((token = strtok(NULL, " ")) != NULL) {
    char *equals = strchr(token, '=');
    if (!equals) continue;
    *equals = 0;
    float value = atof(equals + 1);
    if (!strcmp(token, "soilMin")) settings.customSoilMin = value;
    else if (!strcmp(token, "tMin")) settings.customTempMin = value;
    else if (!strcmp(token, "tMax")) settings.customTempMax = value;
    else if (!strcmp(token, "hMin")) settings.customHumMin = value;
    else if (!strcmp(token, "hMax")) settings.customHumMax = value;
    else if (!strcmp(token, "height")) settings.targetHeightCm = constrain((int)value, 10, 150);
  }
  settings.crop = 0;
  saveSettings();
}

void readRemoteCommands() {
  static char line[160];
  static uint8_t length = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[length] = 0;
      if (!strncmp(line, "CFG ", 4)) applyRemoteConfig(line);
      else if (!strncmp(line, "CAL ", 4)) handleCalibrationCommand(line);
      else if (!strcmp(line, "REFILL")) { tankMl = TANK_CAPACITY_ML; saveTank(); }
      if (!strncmp(line, "CAL ", 4)) report();
      length = 0;
    } else if (length < sizeof(line) - 1) {
      line[length++] = c;
    }
  }
}

void setup() {
  // D0/D1 are reserved for hardware serial to the ESP8266.
  Serial.begin(9600);
  pinMode(PIN_ON, INPUT_PULLUP);
  pinMode(PIN_OFF, INPUT_PULLUP);
  pinMode(PIN_K3, INPUT_PULLUP);
  pinMode(PIN_K4, INPUT_PULLUP);
  pinMode(PIN_K5, INPUT_PULLUP);
  pinMode(PIN_FINDER, OUTPUT);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_SCAN_TRIG, OUTPUT); pinMode(PIN_SCAN_ECHO, INPUT);
  pinMode(PIN_FRONT_TRIG, OUTPUT); pinMode(PIN_FRONT_ECHO, INPUT);
  pinMode(PIN_PUMP, OUTPUT); digitalWrite(PIN_PUMP, LOW);
  pinMode(PIN_BUZZER, OUTPUT); noTone(PIN_BUZZER);
  dht.begin();
  loadSettings();
  loadCalSlots();
  loadTank();
}

void loop() {
  readRemoteCommands();
  handleButtons();
  buzzerTick();
  finderTick();
  unsigned long now = millis();

  if (poweredOn && digitalRead(PIN_PIR) == HIGH && now - lastMotionMs > 30000UL) {
    motionCount++;
    lastMotionMs = now;
  }
  if (poweredOn && uiMode == UI_RUN && now - lastSensorMs >= SENSOR_INTERVAL_MS) {
    lastSensorMs = now;
    sample();
  }
  if (poweredOn && now - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = now;
    report();
  }
}
