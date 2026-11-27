# Crop Monitor

Arduino Uno firmware, a PC bridge, and a Cloudflare Pages dashboard for one crop-monitor build.

```
Uno (USB serial) -> bridge.py (PC) -> Pages Functions (/api/ingest) -> KV -> dashboard
                    bridge.py <- /api/config (thresholds, refill signal)
```

The Uno has no Wi-Fi, so a PC or Raspberry Pi must stay plugged into it by USB.

## Repository layout

| Path | Purpose |
|------|---------|
| `firmware/crop_monitor/crop_monitor.ino` | Uno sketch: sensors, watering, alerts, plant-height sweep |
| `bridge/bridge.py` | Serial to website bridge |
| `site/` | Static dashboard and crop setup page |
| `functions/api/` | Cloudflare Pages Functions: ingest, config, readings, refill |

## Wiring (Uno)

| Part | Uno pin |
|------|---------|
| DHT11 DATA | D2 |
| Motion sensor OUT | D3 |
| HC-SR04 on servo carriage (plant height): TRIG / ECHO | D4 / D5 |
| HC-SR04 fixed, forward (animal proximity): TRIG / ECHO | D6 / D7 |
| Pump driver input (MOSFET or relay) | D8 |
| SG90 signal | D9 |
| Buzzer | D10 |
| Soil probe 1 AOUT | A0 |
| Soil probe 2 AOUT | A1 |
| MQ-135 AOUT | A2 |

Power the pump, servo and buzzer from a separate 5 V supply with a common GND. Do not run the pump from the Uno 5 V pin. Put a flyback diode across the pump.

## Firmware setup

1. Install the Arduino IDE, then the "DHT sensor library" (Adafruit). `Servo` is built in.
2. Open `firmware/crop_monitor/crop_monitor.ino`, check the calibration block:
   - `SOIL_RAW_DRY` / `SOIL_RAW_WET`: read raw values in air and in water.
   - `SCAN_MOUNT_HEIGHT_CM`: carriage sensor height above soil.
   - `PUMP_ML_PER_SEC`: run the pump for 10 s into a measuring cup and divide.
   - `SCAN_START_DEG`, `SCAN_END_DEG`, `SCAN_STEP_DEG`: sweep range and step (default full 0 to 180 in 15 degree steps).
   - Sweep interval: `scanMin` in the default config (5 minutes). The bridge can change it with `CFG scanMin=...`.
3. Upload to the Uno. Serial monitor at 9600 baud should show one JSON line every 10 seconds.

Serial commands accepted by the Uno: `CFG key=value ...`, `REFILL`, `PUMP <ms>` (max 10000), `SCAN`.

## Bridge setup

```bash
pip install pyserial
set CROP_SITE=https://<your-project>.pages.dev
set INGEST_TOKEN=<same value as the INGEST_TOKEN secret>
python bridge/bridge.py --port COM3
```

## Cloudflare Pages setup

1. Create a KV namespace named `crop-kv`.
2. Create a Pages project from this GitHub repo. Build command: none. Build output directory: `site`. Functions are picked up from `functions/`.
3. In the Pages project settings:
   - Bind KV namespace `crop-kv` as `CROP_KV`.
   - Add secrets `INGEST_TOKEN` and `ADMIN_TOKEN` (random strings, for example from a password manager).
4. Redeploy. Open `/crop.html`, enter the admin token, pick a crop.

The admin token is a shared secret kept in the browser. It is not a login.

## Known limits

- Crop thresholds in `functions/lib/crops.js` are starter values, not verified against a dataset. Check temperatures against FAO ECOCROP before relying on them.
- MQ-135 values are raw and uncalibrated. The air alert uses a raw threshold.
- Soil "%" comes from the probe calibration constants, not from a measured water content.
- Tank level is estimated from pump runs, since there is no level sensor. Press "Tank refilled" after each refill.
- The plant-height sweep returns the nearest echo within `SCAN_MAX_CM`. Walls or the chassis inside that range will be read as the plant. Tune `SCAN_MAX_CM` and the mount height on the real build.
- The motion sensor (PIR) is in the feature list but not in the parts list. The sketch assumes a standard HC-SR501-style OUT pin.
- Not yet compiled with `arduino-cli`. Compile in the Arduino IDE before flashing.

## Update: site moved to Floot

The dashboard, crop setup, ultrasound receiver and device endpoints now run on Floot (`/_api/ingest`, `/_api/dashboard`, `/_api/config`). `bridge.py` posts to Floot, not to Cloudflare Pages. The `site/` and `functions/` folders are the earlier Cloudflare version and are kept for reference only.

Firmware additions:
- Red LED (D11) and green LED (D12): green = water OK and no alerts, red blinking = tank below 300 mL, red solid = tank below one shot or another alert.
- Short buzzer beep every 10 minutes while the tank is below 300 mL.
- EEPROM log: one record every 10 minutes, about 72 records kept. Serial command `LOG` dumps them and `CLEARLOG` erases them. Tank volume survives power loss.
- Ultrasound FSK transmitter (`TX` command, plus automatic every 15 minutes). Needs a passive piezo on D10. The receiver page in Floot decodes it. Experimental.
