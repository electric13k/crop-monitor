# Crop Monitor Wiring — detailed text reference

This is the authoritative text wiring reference. The visual diagram is at [`wiring.html`](./wiring.html).

## 1. Power system

Use one four-AA holder made from two 2-cell holders wired in series.

```csharp
AA cell 1 + -> cell 2 −
AA cell 2 + -> cell 3 −
AA cell 3 + -> cell 4 −
AA cell 1 − = battery-pack −
AA cell 4 + = battery-pack +
```

Connect the pack to the LM2596 buck converter:

```
battery-pack + -> LM2596 IN+
battery-pack − -> LM2596 IN−
LM2596 OUT+ -> shared regulated 5 V rail
LM2596 OUT− -> shared common GND rail
```

Before connecting the Uno, ESP32, relay, or sensors, power the LM2596 from the AA pack and adjust its potentiometer with a multimeter until the output is exactly 5.0 V. Do not use the 9 V rectangular battery in parallel with the AA pack. Four AA cells in series are approximately 6 V and retain approximately 700 mAh capacity; series wiring increases voltage, not capacity.

The shared 5 V rail feeds the Uno 5V pin, ESP32 VIN/5V, relay VCC, DHT11, PIR, HC-SR04 modules, soil module, MQ-135, and servo/pump supply as long as the converter can handle their current peaks. Use a converter rated for at least 3 A, preferably 5 A. Put a 470–1000 µF electrolytic capacitor across 5 V and GND near the pump/servo wiring if available.

Every GND listed below must eventually connect to the **same **LM2596 OUT− rail.

## 2. Arduino Uno complete pin map

| Uno pin | Wire to | Purpose |
| --- | --- | --- |
| D0 / TX | 1 kΩ resistor, then ESP32 GPIO16/RX2 | Uno JSON telemetry to ESP32 |
| D1 / RX | ESP32 GPIO17/TX2 | ESP32 commands to Uno |
| D2 | DHT11 DATA | Temperature/humidity |
| D3 | PIR OUT | Motion detection |
| D4 | Moving HC-SR04 TRIG | Plant-height scan trigger |
| D5 | Moving HC-SR04 ECHO | Plant-height scan echo |
| D6 | Lower fixed HC-SR04 TRIG | Plant/soil reference trigger |
| D7 | Lower fixed HC-SR04 ECHO | Plant/soil reference echo |
| D8 | Relay IN | Automatic pump control |
| D9 | SG90 yellow/orange signal | Moves the plant-height HC-SR04 |
| D10 | K1 button output | ON |
| D11 | K3 button output | Crop/calibration |
| D12 | K4 button output | OK |
| D13 | K5 button output | CANCEL |
| A0 | Soil module A0 | The one soil-moisture sensor |
| A1 | Buzzer + | Short detection/error beeps; do not connect a second soil sensor |
| A2 | MQ-135 A0 | The one air-quality sensor |
| A3 | Nothing | Potentiometer removed; leave unused |
| A4 | Finder LED through suitable resistor | Periodic finder flashes |
| A5 | K2 button output | OFF |

The old direct Uno button inputs are no longer used. The ESP32 button board uses `INPUT_PULLUP`: a pressed button connects its GPIO to GND. There is no manual watering input.

## 3. DHT11

For the four-pin DHT11 module/board:

```
DHT11 VCC  -> Uno 5 V
DHT11 DATA -> Uno D2
DHT11 GND  -> common GND
DHT11 A0/D0 -> not used; use the DATA pin labelled DATA/S/D0 according to the module
```

DHT11 is a temperature/humidity sensor, not an air-quality sensor.

## 4. Soil sensor — one only

```
soil VCC -> Uno 5 V
soil GND -> common GND
soil A0  -> Uno A0
soil D0  -> not used
```

The firmware reads the analog output. Do not connect a second soil probe to A1.

## 5. MQ-135 air-quality sensor — one only

```
MQ-135 VCC -> Uno 5 V
MQ-135 GND -> common GND
MQ-135 A0  -> Uno A2
MQ-135 D0  -> not used
```

The project reports this as an air-quality raw value/alert. It does not pretend that the MQ-135 is a calibrated ppm instrument.

## 6. Ultrasonic sensors and servo

Moving sensor for plant height:

```
moving HC-SR04 VCC  -> 5 V
moving HC-SR04 GND  -> common GND
moving HC-SR04 TRIG -> Uno D4
moving HC-SR04 ECHO -> Uno D5
moving HC-SR04 mounted on SG90 horn
SG90 brown/black -> common GND
SG90 red -> 5 V motor rail
SG90 yellow/orange -> Uno D9
```

Lower fixed sensor for plant/soil reference diswhat is tance:

```
lower HC-SR04 VCC  -> 5 V
lower HC-SR04 GND  -> common GND
lower HC-SR04 TRIG -> Uno D6
lower HC-SR04 ECHO -> Uno D7
```

There is no ultrasonic sensor on top. The moving sensor scans the plant top; the lower fixed sensor supplies the reference distance used for height calibration.

## 7. ESP32 button board — no potentiometer

Do not install the potentiometer. Connect the button board common ground to ESP32 GND. Each button output goes to the listed ESP32 GPIO; the firmware enables the internal pull-up, so a pressed button reads LOW.

```
button-board GND -> ESP32 GND
K1 -> ESP32 GPIO4   (ON)
K2 -> ESP32 GPIO5   (OFF)
K3 -> ESP32 GPIO13  (BACK / decrease crop)
K4 -> ESP32 GPIO14  (NEXT / increase crop)
K5 -> ESP32 GPIO25  (DECREASE height)
K6 -> ESP32 GPIO26  (INCREASE height)
K7 -> ESP32 GPIO27  (OK / save)
K8 -> ESP32 GPIO33  (CANCEL)
```

Menu sequence: press NEXT or BACK to enter crop selection, use BACK/NEXT to browse the crop list, press OK, then use K5/K6 to change plant height in 5 cm steps. Press OK again to send the crop and height to the Uno and start ultrasonic calibration. CANCEL exits without saving. K1 and K2 send ON/OFF to the Uno; watering remains automatic and has no manual-water button.

## 8. Relay and pump

Relay control side:

```
relay VCC -> shared regulated 5 V
relay GND -> common GND
relay IN  -> Uno D8
```

Relay contact/load side:

```
shared 5 V rail -> relay COM
relay NO         -> pump positive
pump negative    -> common GND
relay NC         -> leave unused
```

The relay is the pump switch. The pump must never connect directly to Uno D8 or another GPIO. The pump runs automatically only when soil moisture is below the active threshold, the Uno is ON, the cooldown has elapsed, and the tank estimate is sufficient. The phone refill button only resets the tank estimate after a physical refill; it does not start the pump.

## 9. Uno-to-ESP32 serial and level shifting

The Uno transmits 5 V logic, but the ESP32 RX2 pin is 3.3 V logic. Use this divider:

```
Uno D0/TX ---- 1 kΩ ----+---- ESP32 GPIO16/RX2
                         |
                         2 kΩ
                         |
                        GND
```

The reverse direction is safe:

```
ESP32 GPIO17/TX2 (3.3 V) -> Uno D1/RX
Uno GND                  -> ESP32 GND
```

Do not connect Uno D0/TX directly to ESP32 GPIO16. Disconnect D0/D1 during Uno upload if the serial connection interferes with the bootloader, then reconnect it afterward.

## 10. ESP32 and HW-069/TM1637

Power the ESP32 DevKit from the regulated 5 V rail through VIN/5V, not the 3V3 pin:

```
regulated 5 V -> ESP32 VIN/5V
common GND    -> ESP32 GND
```

The display is safest at ESP32 3.3 V logic voltage:

```
HW-069 CLK -> ESP32 GPIO18
HW-069 DIO -> ESP32 GPIO19
HW-069 VCC -> ESP32 3V3
HW-069 GND -> ESP32 GND
```

The ESP32 stores Uno readings in LittleFS, uploads batches to Cloudflare when Wi-Fi is available, polls crop configuration, drives the rotating/flashing display pages, and runs the button menu.

### Buzzer and display behavior

Connect an active buzzer module or piezo buzzer with its positive lead to Uno A1 and its negative lead to common GND. The Uno gives **two short beeps** when the moving servo-mounted ultrasonic sensor detects the crop top. It gives **three short beeps** when the lower fixed ultrasonic sensor measures less than 10 cm from the crop. Alert bit `16` is also set for the too-close condition.

The TM1637 display is driven by the ESP32 and rotates every 2.5 seconds. The four-digit format uses a short label plus a value: `t25C` temperature in °C, `H060` humidity %, `S045` soil %, `h030` crop height in cm, `d012` lower-sensor crop distance in cm, `t650` tank estimate in mL, and `E016` alert mask. Values over two digits use all three numeric positions, so the unit letter is omitted but the page label identifies the unit.

While the Uno is in crop or height edit mode, the display shows `E##C` for crop-sector editing or `E##h` for height editing and blinks. After K4 saves the setting, the display becomes solid; the next rotation returns to the normal telemetry pages. The display cannot show full words or arbitrary unit text because a TM1637 has only four seven-segment digits, so compact labels are used.

## 11. Final data path

```
Sensors -> Arduino Uno
ESP32 buttons -> ESP32 menu -> UART2 -> Uno
Arduino Uno -> JSON at 9600 baud -> voltage divider -> ESP32
ESP32 -> LittleFS queue -> HTTPS /api/ingest -> Cloudflare KV
Phone -> Cloudflare Pages dashboard -> /api/stream SSE + /api/readings fallback
```
