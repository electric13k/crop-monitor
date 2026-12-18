# Crop Monitor — hybrid Arduino Uno + ESP32

This build uses the Arduino Uno for real-time sensors, calibration, automatic watering, and relay safety. A NodeMCU ESP32 provides Wi-Fi, the phone dashboard, and the HW-069/TM1637 4-digit display. Cloudflare Pages hosts the dashboard and API.

The referenced [Smart Crop Monitoring System](https://github.com/Abhishek-A2077/Smart-Crop-Monitoring-System) was used as a dashboard/MQTT data-model reference. Its Python script simulates sensors; it is not the device firmware. Do not reuse its exposed MQTT token.

## Files

- `firmware/crop_monitor/crop_monitor.ino` — Uno sensors, servo, relay pump, buzzer, EEPROM, and JSON serial output.
- `firmware/esp32_crop_monitor/esp32_crop_monitor.ino` — ESP32 buttons, Wi-Fi upload, menu, and TM1637 display.
- `site/` — Cloudflare Pages mobile dashboard.
- `web/` — HeroUI v3 React dashboard source.
- `functions/api/` — Cloudflare Pages Functions and KV API.
- `docs/wiring.html` — phone-friendly visual wiring diagram.
- `docs/wiring.md` — detailed text wiring reference.

## Power: four AA batteries

Use four AA batteries in series. Four alkaline cells provide about 6 V. Their capacity remains approximately 700 mAh in series; it does not become 2800 mAh.

```text
4×AA holder + -> LM2596 IN+
4×AA holder − -> LM2596 IN−
LM2596 OUT+  -> shared regulated 5 V rail
LM2596 OUT−  -> shared GND rail
```

Adjust the LM2596 with a multimeter to exactly 5.0 V before connecting electronics. The LM2596 is a step-down converter and is not suitable for three cells. A rectangular 9 V battery may feed it electrically, but is a poor pump/servo supply and should not be connected with the AA pack.

Use a 5 V converter/supply rated for at least 3 A; 5 A is preferable because a pump and SG90 servo have startup surges. Add 470–1000 µF across the 5 V/GND rails near the motor wiring. The relay switches the pump; it does not regulate voltage.

## Uno pin map

| Uno pin | Connection |
|---|---|
| D0 | Hardware serial TX to ESP32 RX through divider |
| D1 | Hardware serial RX from ESP32 TX |
| D2 | DHT11 DATA |
| D3 | PIR OUT |
| D4/D5 | Moving plant-height HC-SR04 TRIG/ECHO |
| D6/D7 | Lower fixed plant-distance HC-SR04 TRIG/ECHO |
| D8 | Relay IN for pump |
| D9 | SG90 yellow signal |
| D10 | K1 ON |
| D11 | K3 crop/calibration |
| D12 | K4 OK |
| D13 | K5 CANCEL |
| A0 | Single soil module A0 |
| A1 | Buzzer + |
| A2 | MQ-135 module A0 |
| A3 | Unused |
| A4 | Finder LED |
| A5 | K2 OFF |

The Uno uses 5 V logic. The ESP32 uses 3.3 V logic.

## Serial voltage divider

```text
Uno D0/TX -> 1 kΩ -> ESP32 GPIO16/RX2
ESP32 GPIO16/RX2 -> 2 kΩ -> GND
ESP32 GPIO17/TX2 -> Uno D1/RX
Uno GND <-> ESP32 GND
```

Do not connect Uno TX directly to ESP32 GPIO16/RX2.

## Sensors

```text
DHT11: VCC→5V, DATA→D2, GND→GND
PIR:   VCC→5V, OUT→D3, GND→GND

Moving HC-SR04 on SG90: TRIG→D4, ECHO→D5
Lower fixed HC-SR04:      TRIG→D6, ECHO→D7

Single soil module: VCC→5V, GND→GND, A0→Uno A0, D0 unused
MQ-135:             VCC→5V, GND→GND, A0→Uno A2, D0 unused

No potentiometer is required. The ESP32 button module controls crop and height selection.
```

The moving ultrasonic sensor measures plant height. The lower fixed sensor measures the plant/soil reference distance. There is no ultrasonic sensor on top.

## Buttons

The 8-key board is connected to the ESP32. Connect its common GND to ESP32 GND. The ESP32 uses internal pull-ups, so each pressed button connects its GPIO to GND:

```text
K1 -> ESP32 GPIO4   ON
K2 -> ESP32 GPIO5   OFF
K3 -> ESP32 GPIO13  BACK
K4 -> ESP32 GPIO14  NEXT
K5 -> ESP32 GPIO25  DECREASE
K6 -> ESP32 GPIO26  INCREASE
K7 -> ESP32 GPIO27  OK
K8 -> ESP32 GPIO33  CANCEL
```

Use the ESP32 button map: K1 ON, K2 OFF, K3 BACK, K4 NEXT, K5 DECREASE, K6 INCREASE, K7 OK, K8 CANCEL. Each button connects its ESP32 GPIO to GND and uses `INPUT_PULLUP`.

## Relay and pump

Relay control:

```text
Relay VCC -> 5 V rail
Relay GND -> common GND
Relay IN  -> Uno D8
```

Pump switching:

```text
5 V rail -> relay COM
relay NO  -> pump positive
pump negative -> common GND
```

Use COM and NO, not NC. The pump runs only automatically when soil is below the selected threshold. There is no manual-water button.

## ESP32 and TM1637/HW-069 display

```text
HW-069 CLK -> ESP32 GPIO18
HW-069 DIO -> ESP32 GPIO19
HW-069 GND -> ESP32 GND
HW-069 VCC -> ESP32 3V3
```

The ESP32 firmware displays rotating values and flashing error numbers. It reads JSON from the Uno and stores every reading in its local LittleFS flash queue before attempting upload. This prevents readings from being lost during Wi-Fi outages or while the phone is disconnected.

## Cloudflare Pages setup

1. Create a Cloudflare Pages project from this repository.
2. Build command: `npm run build`.
3. Build output directory: `site`.
4. The dashboard uses HeroUI v3 with React 19, Tailwind CSS v4, `@heroui/react`, and `@heroui/styles`.
5. Bind a KV namespace named `CROP_KV`.
6. Add Pages secrets:
   - `INGEST_TOKEN` — long random token used by the ESP32.
7. Deploy.
8. In `firmware/esp32_crop_monitor/esp32_crop_monitor.ino`, set `WIFI_SSID`, `WIFI_PASSWORD`, `CLOUDFLARE_INGEST_URL`, and `INGEST_TOKEN`.

The dashboard is opened from the Cloudflare Pages URL. It shows temperature, humidity, soil, plant height, distance, tank estimate, alerts, crop presets, and a custom crop form. The refill button only acknowledges that the physical tank was refilled; it does not manually run the pump.

### Data flow and live updates

```text
Uno sensors -> ESP32 LittleFS queue -> Cloudflare /api/ingest
                                      -> CROP_KV latest + history
Phone dashboard <- /api/stream SSE <- Cloudflare Pages Function
Phone dashboard <- /api/readings polling fallback
```

The ESP32 sends up to five queued readings per batch whenever Wi-Fi is available. Successful batches are removed from LittleFS; failed batches remain for retry. The queue is capped to approximately 24 KB and keeps the most recent entries. The dashboard opens an SSE connection to `/api/stream`, which checks the latest KV item approximately every 2.5 seconds and reconnects automatically. A 15-second `/api/readings` poll remains as a fallback for browsers or proxies that do not support streaming.

## Crop presets and custom crop

The Cloudflare API includes expanded presets: tomato, pepper, cucumber, lettuce, spinach, basil, mint, strawberry, bean, radish, marigold, potato, carrot, onion, garlic, corn, pea, okra, eggplant, rose, sunflower, and CUSTOM.

The custom profile accepts a name, soil threshold, temperature range, humidity range, and target height. The Uno remains the safety controller and continues automatic watering using the last stored settings if Wi-Fi disappears.

## Upload order

1. Install the Adafruit DHT sensor library and Adafruit Unified Sensor library.
2. Upload the Uno sketch with D0/D1 serial wires disconnected if necessary.
3. Set the ESP32 Wi-Fi and Cloudflare constants.
4. Install `TM1637Display` in Arduino IDE. Select an ESP32 Dev Module and use the ESP32 LittleFS filesystem uploader if needed.
5. Select an ESP32 Dev Module board and upload `firmware/esp32_crop_monitor/esp32_crop_monitor.ino`.
6. Connect the serial divider and common ground.
7. Set the dashboard secrets and deploy Pages.

Open `docs/wiring.html` locally for the visual wiring diagram.
