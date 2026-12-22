# K-button controls guide

The 8-key board uses only K1–K4. K5–K8 stay disconnected. The board is powered from the regulated 5 V rail and common GND. Each key connects to its own Uno input; the firmware uses `INPUT_PULLUP`, so a pressed key reads LOW.

## Pin connections

| Button | Arduino Uno | Function |
|---|---:|---|
| K1 | D10 | ON/OFF toggle |
| K2 | D11 | BACK / decrease |
| K3 | D12 | NEXT / increase |
| K4 | D13 | OK / SAVE; hold to CANCEL |
| K5–K8 | — | Unused; leave disconnected |

## Operating the controls

1. **K1 — Power:** press to toggle the monitor ON or OFF.
2. **K2 or K3 — Enter crop selection:** from normal run mode, press either key to open crop editing.
3. **K2 / K3 — Choose crop:** K2 moves to the previous stored crop; K3 moves to the next crop.
4. **K4 — Confirm crop:** a short press advances to target-height editing.
5. **K2 / K3 — Adjust target height:** K2 decreases the target by 5 cm; K3 increases it by 5 cm. The allowed range is 10–150 cm.
6. **K4 — Calibrate and save:** a short press runs the ultrasonic calibration and saves the settings to EEPROM.
7. **K4 — Cancel:** hold for at least 0.9 seconds while editing or on the saved screen. The firmware reloads the last saved settings and returns to run mode.

## Important notes

- K4 is time-sensitive: a short press confirms/saves; a hold of 0.9 seconds or longer cancels.
- K5–K8 are not used.
- There is no manual-water button.
- Watering is a soil-moisture reminder only. The pump and relay have been removed; D7 remains reserved and the pin assignments are unchanged.
- The TM1637 is a four-digit status display. The phone dashboard provides the longer instructions and readings.
