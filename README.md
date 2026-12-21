# Crop Monitor — hybrid Arduino Uno + ESP8266

This build uses the Arduino Uno for real-time sensors, calibration, and soil-moisture watering reminders. Automatic pump operation has been removed; D7 remains reserved and pin assignments are unchanged. A NodeMCU ESP8266 provides Wi-Fi, the phone dashboard, and the HW-069/TM1637 4-digit display. Cloudflare Pages hosts the dashboard and API.

The referenced [Smart Crop Monitoring System](https://github.com/Abhishek-A2077/Smart-Crop-Monitoring-System) was used as a dashboard/MQTT data-model reference. Its Python script simulates sensors; it is not the device firmware. Do not reuse its exposed MQTT token.

## Files

- `firmware/crop_monitor/crop_monitor.ino` — Uno sensors, buttons, servo, EEPROM, soil-threshold reminder, and JSON serial output.
- `firmware/esp8266_crop_monitor/esp8266_crop_monitor.ino` — ESP8266 Wi-Fi upload and TM1637 display.
- `site/` — Cloudflare Pages mobile dashboard.
- `web/` — HeroUI v3 React dashboard source.
- `functions/api/` — Cloudflare Pages Functions and KV API.
- `docs/wiring.html` — phone-friendly visual wiring diagram.
- `docs/breadboard.html` — dedicated Tinkercad-style top-down breadboard layout.
- `docs/wiring.md` — detailed text wiring reference.

## Power: four 1.5 V alkaline AA cells

Use two separate 2-cell holders wired in series with four matching 1.5 V alkaline AA cells. This provides approximately 6 V nominal, enough for the LM2596 to regulate a stable 5.0 V output. Do not mix alkaline and rechargeable cells.

```text
Holder 1 − -> LM2596 IN−
Holder 1 + -> Holder 2 −
Holder 2 + -> LM2596 IN+
LM2596 OUT+  -> shared regulated 5 V rail
LM2596 OUT−  -> shared GND rail
```

Adjust the LM2596 with a multimeter to exactly 5.0 V before connecting electronics. Four 1.2 V rechargeable cells are not a substitute here because 4.8 V is too low for a stable LM2596 5 V output. Never recharge alkaline cells or connect the 9 V battery in parallel with the AA pack.

Use a 5 V converter/supply rated for at least 3 A; 5 A is preferable because a pump and SG90 servo have startup surges. Add 470–1000 µF across the 5 V/GND rails near the motor wiring. The relay switches the pump; it does not regulate voltage.

## Uno pin map

| Uno pin | Connection |
|---|---|
| D0 | Hardware serial TX to ESP8266 RX through divider |
| D1 | Hardware serial RX from ESP8266 TX |
| D2 | DHT11 DATA |
| D3/D4 | Moving plant-height HC-SR04 TRIG/ECHO |
| D5/D6 | Lower fixed plant-distance HC-SR04 TRIG/ECHO |
| D7 | Relay IN for pump |
| D8 | SG90 yellow signal |
| D9 | Unused |
| D10 | K1 ON/OFF toggle |
| D11 | K2 BACK / DECREASE |
| D12 | K3 NEXT / INCREASE |
| D13 | K4 OK / SAVE |
| A0 | Single soil module A0 |
| A1 | Buzzer + |
| A2 | MQ-135 module A0 |
| A3 | Unused |
| A4 | Finder LED: 15 s ON / 5 s OFF repeating cycle |
| A5 | Unused |

The Uno uses 5 V logic. The ESP8266 uses 3.3 V logic.

## Serial voltage divider

```text
Uno D0/TX -> 1 kΩ -> ESP8266 RX
ESP8266 RX -> 2 kΩ -> GND
ESP8266 TX -> Uno D1/RX
Uno GND <-> ESP8266 GND
```

Do not connect Uno TX directly to ESP8266 RX.

## Sensors

```text
DHT11: VCC→5V, DATA→D2, GND→GND

Moving HC-SR04 on SG90: TRIG→D3, ECHO→D4
Lower fixed HC-SR04:      TRIG→D5, ECHO→D6

Single soil module: VCC→5V, GND→GND, A0→Uno A0, D0 unused
MQ-135:             VCC→5V, GND→GND, A0→Uno A2, D0 unused

```

The moving ultrasonic sensor measures plant height. The lower fixed sensor measures the plant/soil reference distance. There is no ultrasonic sensor on top.

## Buttons

The 8-key board uses four direct inputs. Connect its VCC to the shared regulated 5 V rail and GND to common GND:

```text
K1 -> Uno D10  ON/OFF toggle
K2 -> Uno D11  BACK / DECREASE
K3 -> Uno D12  NEXT / INCREASE
K4 -> Uno D13  short press OK / SAVE; long press CANCEL
```

Leave K5–K8 disconnected. Inputs use `INPUT_PULLUP`, so a pressed key is LOW. K1 toggles power; K2/K3 browse or adjust; K4 short-press confirms/saves and long-press cancels. There is no potentiometer and no manual-water button.

## Relay and pump

Relay control:

```text
Relay VCC -> 5 V rail
Relay GND -> common GND
Relay IN  -> Uno D7
```

Pump switching:

```text
5 V rail -> relay COM
relay NO  -> pump positive
pump negative -> common GND
```

Use COM and NO, not NC. The pump runs only automatically when soil is below the selected threshold. There is no manual-water button.

## ESP8266 and TM1637/HW-069 display

```text
HW-069 CLK -> ESP8266 D1/GPIO5
HW-069 DIO -> ESP8266 D2/GPIO4
HW-069 GND -> ESP8266 GND
HW-069 VCC -> ESP8266 3V3
```

The ESP8266 firmware displays rotating values and flashing error numbers. It reads JSON from the Uno and stores every reading in its local LittleFS flash queue before attempting upload. This prevents readings from being lost during Wi-Fi outages or while the phone is disconnected.

## Cloudflare Pages setup

1. Create a Cloudflare Pages project from this repository.
2. Build command: `npm run build`.
3. Build output directory: `site`.
4. The dashboard uses HeroUI v3 with React 19, Tailwind CSS v4, `@heroui/react`, and `@heroui/styles`.
5. Bind a KV namespace named `CROP_KV`.
6. Add Pages secrets:
   - `INGEST_TOKEN` — long random token used by the ESP8266.
   - `ADMIN_TOKEN` — long random token used by dashboard editing/refill acknowledgement.
7. Deploy.
8. In `firmware/esp8266_crop_monitor/esp8266_crop_monitor.ino`, set `WIFI_SSID`, `WIFI_PASSWORD`, `CLOUDFLARE_INGEST_URL`, and `INGEST_TOKEN`.

The dashboard is opened from the Cloudflare Pages URL. It shows temperature, humidity, soil, plant height, distance, alerts, crop presets, a custom crop form, and a soil-moisture watering reminder. The reminder is based on the selected crop's soil threshold; it does not activate a pump.

### Data flow and live updates

```text
Uno sensors -> ESP8266 LittleFS queue -> Cloudflare /api/ingest
                                      -> CROP_KV latest + history
Phone dashboard <- /api/stream SSE <- Cloudflare Pages Function
Phone dashboard <- /api/readings polling fallback
```

The ESP8266 sends up to five queued readings per batch whenever Wi-Fi is available. Successful batches are removed from LittleFS; failed batches remain for retry. The queue is capped to approximately 24 KB and keeps the most recent entries. The dashboard opens an SSE connection to `/api/stream`, which checks the latest KV item approximately every 2.5 seconds and reconnects automatically. A 15-second `/api/readings` poll remains as a fallback for browsers or proxies that do not support streaming.

## Crop presets and custom crop

The Cloudflare API includes expanded presets: tomato, pepper, cucumber, lettuce, spinach, basil, mint, strawberry, bean, radish, marigold, potato, carrot, onion, garlic, corn, pea, okra, eggplant, rose, sunflower, and CUSTOM.

The custom profile accepts a name, soil threshold, temperature range, humidity range, and target height. The Uno remains the local controller and continues evaluating the selected crop's soil-moisture threshold if Wi-Fi disappears; the watering reminder is generated locally.

## Upload order

1. Install the Adafruit DHT sensor library and Adafruit Unified Sensor library.
2. Upload the Uno sketch with D0/D1 serial wires disconnected if necessary.
3. Set the ESP8266 Wi-Fi and Cloudflare constants.
4. Install `TM1637Display` in Arduino IDE. `LittleFS` is included with the ESP8266 board package; select a filesystem layout that reserves flash for LittleFS.
5. Select a NodeMCU 1.0 ESP-12E board and upload the ESP8266 sketch.
6. Connect the serial divider and common ground.
7. Set the dashboard secrets and deploy Pages.

Open `docs/wiring.html` locally for the visual wiring diagram.


## Phone-led multi-crop calibration

The dashboard asks for the number of crop profiles first, from 1 to 8. It then gathers the selected crop's common soil, temperature, and humidity profile and guides the user through each crop individually. The lower fixed ultrasonic captures the row/soil reference, the SG90 moves the plant-height ultrasonic sideways in small increments for the crop position, and the user manually tilts the ultrasonic bracket to capture the crop-top distance. The TM1637 remains a compact status display; it does not attempt to show the full wizard.

The Uno stores one EEPROM slot per crop. Height is calculated as:

```text
heightCm = max(0, rowDistanceCm - topDistanceCm)
```

The side distance and servo angle identify the crop position and are stored separately. The phone sends sequenced `CAL START`, `CAL ROW`, `CAL MOVE`, `CAL SIDE`, `CAL TOP`, `CAL SAVE`, and `CAL CANCEL` commands through the ESP8266. Cancel leaves the previous EEPROM-saved values intact. See [`docs/wiring.md`](docs/wiring.md#12-phone-led-multi-crop-calibration) for the complete procedure and compact display codes.
