# Crop Monitor Wiring — detailed text reference

This is the authoritative text wiring reference. The exact overview is at [`wiring.html`](./wiring.html), and the dedicated top-down breadboard layout is at [`breadboard.html`](./breadboard.html).

## 1. Power system

Use your two separate 2-cell holders in series. Because your cells are 1.2 V rechargeable cells, the four-cell pack is about 4.8 V nominal, not 6 V.

```text
Holder 1 black/− -> battery-pack − -> LM2596 IN−
Holder 1 red/+    -> Holder 2 black/−
Holder 2 red/+    -> battery-pack + -> LM2596 IN+
```

Connect the pack to the LM2596 buck converter:

```text
battery-pack + -> LM2596 IN+
battery-pack − -> LM2596 IN−
LM2596 OUT+ -> shared regulated 5 V rail
LM2596 OUT− -> shared common GND rail
```

**Important:** four 1.2 V cells are too low for this LM2596-to-5 V arrangement. An LM2596 is a step-down converter; it cannot boost 4.8 V to a stable 5.0 V. Do not connect this four-cell pack to the 5 V rail and assume it is regulated.

For the complete system, use one of these options:

1. **Recommended:** use five 1.2 V cells in series, giving about 6.0 V nominal, then adjust the LM2596 OUT to exactly 5.0 V. This requires a fifth cell/holder arrangement.
2. Use a **5 V boost converter** rated for the pump and servo current instead of the LM2596. The boost converter must be rated for the motor startup current.
3. For a temporary electronics-only test, a 9 V rectangular battery can feed the LM2596, but it is a poor source for the pump and servo and should not be treated as the final power system.

Do not combine the 9 V battery and the four-cell pack in parallel. Series wiring increases voltage, not capacity; four 2450 mAh cells remain approximately 2450 mAh in series. Their nominal stored energy is about 11.8 Wh before converter and load losses.

The shared 5 V rail feeds the Uno 5V pin, ESP8266 VIN/VU, relay VCC, DHT11, PIR, HC-SR04 modules, soil module, MQ-135, and servo/pump supply as long as the converter can handle their current peaks. Use a converter rated for at least 3 A, preferably 5 A. Put a 470–1000 µF electrolytic capacitor across 5 V and GND near the pump/servo wiring if available.

Every GND listed below must eventually connect to the same LM2596 OUT− rail.

## 2. Arduino Uno complete pin map

| Uno pin | Wire to | Purpose |
|---|---|---|
| D0 / TX | 1 kΩ resistor, then ESP8266 RX | Uno JSON telemetry to ESP |
| D1 / RX | ESP8266 TX | ESP commands to Uno |
| D2 | DHT11 DATA | Temperature/humidity |
| D3 | PIR OUT | Motion detection |
| D4 | Moving HC-SR04 TRIG | Plant-height scan trigger |
| D5 | Moving HC-SR04 ECHO | Plant-height scan echo |
| D6 | Lower fixed HC-SR04 TRIG | Plant/soil reference trigger |
| D7 | Lower fixed HC-SR04 ECHO | Plant/soil reference echo |
| D8 | Relay IN | Automatic pump control |
| D9 | SG90 yellow/orange signal | Moves the plant-height HC-SR04 |
| D10 | K1 button output | ON/OFF toggle |
| D11 | K3 button output | BACK / DECREASE |
| D12 | K4 button output | NEXT / INCREASE |
| D13 | K5 button output | OK / SAVE |
| A0 | Soil module A0 | The one soil-moisture sensor |
| A1 | Buzzer + | Short detection/error beeps; do not connect a second soil sensor |
| A2 | MQ-135 A0 | The one air-quality sensor |
| A3 | unused | — |
| A4 | Finder LED through suitable resistor | 15 s ON / 5 s OFF finder cycle |
| A5 | unused K2 output | — |

The button inputs use `INPUT_PULLUP`: a pressed button reads LOW. K2, K6, K7, and K8 remain unused. There is no manual watering input.

## 3. DHT11

For the four-pin DHT11 module/board:

```text
DHT11 VCC  -> Uno 5 V
DHT11 DATA -> Uno D2
DHT11 GND  -> common GND
DHT11 A0/D0 -> not used; use the DATA pin labelled DATA/S/D0 according to the module
```

DHT11 is a temperature/humidity sensor, not an air-quality sensor.

## 4. Soil sensor — one only

```text
soil VCC -> Uno 5 V
soil GND -> common GND
soil A0  -> Uno A0
soil D0  -> not used
```

The firmware reads the analog output. Do not connect a second soil probe to A1.

## 5. MQ-135 air-quality sensor — one only

```text
MQ-135 VCC -> Uno 5 V
MQ-135 GND -> common GND
MQ-135 A0  -> Uno A2
MQ-135 D0  -> not used
```

The project reports this as an air-quality raw value/alert. It does not pretend that the MQ-135 is a calibrated ppm instrument.

## 6. Ultrasonic sensors and servo

Moving sensor for plant height:

```text
moving HC-SR04 VCC  -> 5 V
moving HC-SR04 GND  -> common GND
moving HC-SR04 TRIG -> Uno D4
moving HC-SR04 ECHO -> Uno D5
moving HC-SR04 mounted on SG90 horn
SG90 brown/black -> common GND
SG90 red -> 5 V motor rail
SG90 yellow/orange -> Uno D9
```

Lower fixed sensor for plant/soil reference distance:

```text
lower HC-SR04 VCC  -> 5 V
lower HC-SR04 GND  -> common GND
lower HC-SR04 TRIG -> Uno D6
lower HC-SR04 ECHO -> Uno D7
```

There is no ultrasonic sensor on top. The moving sensor scans the plant top; the lower fixed sensor supplies the reference distance used for height calibration.

## 7. Button board — no potentiometer

Button board power and signals:

```text
button-board VCC -> shared regulated 5 V rail
button-board GND -> common GND rail
K1 -> Uno D10  (ON/OFF toggle)
K2 -> Uno A5   (unused)
K3 -> Uno D11  (BACK / DECREASE)
K4 -> Uno D12  (NEXT / INCREASE)
K5 -> Uno D13  (short press OK / SAVE; long press CANCEL)
K6, K7, K8 -> leave disconnected
```

The button board is powered from 5 V, but its button outputs only go to the Uno input pins. Do not connect its 5 V VCC or any 5 V signal to an ESP8266 GPIO. The Uno inputs use `INPUT_PULLUP`, so pressing a button connects the corresponding input to GND and reads LOW.

K1 toggles the Uno between ON and OFF. In run mode, press K3 or K4 to enter crop editing. In crop editing, K3 goes backward and K4 goes forward through the stored crops. K5 short-press moves to height editing; K3 decreases the target height by 5 cm and K4 increases it by 5 cm. K5 short-press calibrates and saves. Hold K5 for at least 0.9 seconds while editing to cancel and restore the last saved settings. K2 and K6–K8 are not connected.

## 8. Relay and pump

Relay control side:

```text
relay VCC -> shared regulated 5 V
relay GND -> common GND
relay IN  -> Uno D8
```

Relay contact/load side:

```text
shared 5 V rail -> relay COM
relay NO         -> pump positive
pump negative    -> common GND
relay NC         -> leave unused
```

The relay is the pump switch. The pump must never connect directly to Uno D8 or another GPIO. The pump runs automatically only when soil moisture is below the active threshold, the Uno is ON, the cooldown has elapsed, and the tank estimate is sufficient. The phone refill button only resets the tank estimate after a physical refill; it does not start the pump.

## 9. Uno-to-ESP8266 serial and level shifting

The Uno transmits 5 V logic, but the ESP8266 RX pin is 3.3 V logic. Use this divider:

```text
Uno D0/TX ---- 1 kΩ ----+---- ESP8266 RX
                         |
                         2 kΩ
                         |
                        GND
```

The reverse direction is safe:

```text
ESP8266 TX (3.3 V) -> Uno D1/RX
Uno GND             -> ESP8266 GND
```

Do not connect Uno D0/TX directly to ESP8266 RX. Disconnect D0/D1 during Uno upload if the serial connection interferes with the bootloader, then reconnect it afterward.

## 10. ESP8266 and HW-069/TM1637

Power the NodeMCU from the regulated 5 V rail through VIN/VU, not the 3V3 pin:

```text
regulated 5 V -> NodeMCU VIN/VU
common GND    -> NodeMCU GND
```

The display is safest at ESP8266 logic voltage:

```text
HW-069 CLK -> ESP8266 D1 / GPIO5
HW-069 DIO -> ESP8266 D2 / GPIO4
HW-069 VCC -> ESP8266 3V3
HW-069 GND -> ESP8266 GND
```

The ESP8266 stores Uno readings in LittleFS, uploads batches to Cloudflare when Wi-Fi is available, polls crop configuration, and drives the rotating/flashing display pages.

### Buzzer and display behavior

Connect an active buzzer module or piezo buzzer with its positive lead to Uno A1 and its negative lead to common GND. The Uno gives **two short beeps** when the moving servo-mounted ultrasonic sensor detects the crop top. It gives **three short beeps** when the lower fixed ultrasonic sensor measures less than 10 cm from the crop. Alert bit `16` is also set for the too-close condition.

The TM1637 display is driven by the ESP8266 and rotates every 2.5 seconds. The four-digit format uses a short label plus a value: `t25C` temperature in °C, `H060` humidity %, `S045` soil %, `h030` crop height in cm, `d012` lower-sensor crop distance in cm, `t650` tank estimate in mL, and `E016` alert mask. Values over two digits use all three numeric positions, so the unit letter is omitted but the page label identifies the unit.

While the Uno is in crop or height edit mode, the display shows `E##C` for crop editing or `E##h` for height editing and blinks. After a short K5 press saves the setting, the display becomes solid; the next rotation returns to the normal telemetry pages. A long K5 press cancels and restores the last saved values. The display cannot show full words or arbitrary unit text because a TM1637 has only four seven-segment digits, so compact labels are used.

## 11. Final data path

```text
Sensors/buttons -> Arduino Uno
Arduino Uno -> JSON at 9600 baud -> voltage divider -> ESP8266
ESP8266 -> LittleFS queue -> HTTPS /api/ingest -> Cloudflare KV
Phone -> Cloudflare Pages dashboard -> /api/stream SSE + /api/readings fallback
```
