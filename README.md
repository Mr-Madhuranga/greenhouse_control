# Greenhouse Monitor & Control (Arduino)

A non-blocking, safety-focused Arduino greenhouse controller featuring **hysteresis control**, **VPD (Vapor Pressure Deficit) calculation**, **dry-run pump protection**, **sensor fault fail-safes**, **JSON telemetry**, and **manual Serial overrides**.

## Features

- **Environmental Monitoring:** Reads temperature & humidity (DHT22), soil moisture (analog capacitive sensor with averaging), ambient light (LDR), and water tank level (float switch).
- **VPD Calculation:** Computes Vapor Pressure Deficit (kPa) using the Tetens formula to help track transpiration and plant stress.
- **Anti-Chatter Hysteresis:** Separate ON/OFF thresholds prevent relays from rapid switching.
- **Actuator Safety & Interlocks:**
  - Exhaust fan and heater do not run simultaneously.
  - Water pump enforces dry-run protection (float switch), max pulse runtime (`15s`), and cooldown (`60s`).
  - Fail-safe mode on DHT22 fault stops heater/pump and keeps the fan ON.
- **Non-Blocking Loop:** Uses `millis()` instead of `delay()` so Serial commands remain responsive.
- **JSON Telemetry & Manual Control:** Emits JSON lines over UART (`115200` baud) for dashboards, ESP32 bridges, or loggers.

## Hardware & Pin Map

| Component | Pin | Notes |
| :--- | :--- | :--- |
| DHT22 Sensor | `D2` | Add a 10kΩ pull-up resistor on data line |
| Capacitive Soil Moisture | `A0` | Calibrate `SOIL_DRY_RAW` and `SOIL_WET_RAW` |
| LDR / Light Sensor | `A1` | Use a voltage divider (e.g., 10kΩ) |
| Tank Float Switch | `D3` | `INPUT_PULLUP`; verify wiring polarity before powering pump |
| Exhaust Fan Relay | `D7` | Active-LOW by default (`RELAY_ACTIVE_LOW = true`) |
| Heater / Mist Relay | `D8` | Active-LOW by default |
| Water Pump Relay | `D6` | Active-LOW by default |
| Grow Light Output | `D9` | Relay or PWM MOSFET (check `RELAY_ACTIVE_LOW`) |

> **Power Safety:** Drive pumps, heaters, and relay coils from a separate power supply with a common ground (`GND`). Add flyback/kickback protection where needed for inductive loads.

## Software & Libraries

- **Arduino IDE** (v2.x recommended)
- **DHT sensor library** by Adafruit (`adafruit/DHT-sensor-library` — install via Arduino Library Manager)

## Setup & Usage

1. Place the sketch in `greenhouse_pro/greenhouse_pro.ino`.
2. Open it in Arduino IDE, select your board and COM port, and verify ADC/calibration constants match your MCU (e.g., 10-bit `0–1023` on Uno/Nano vs. higher-resolution ADCs).
3. Upload the sketch.
4. Open **Serial Monitor** at **115200 baud** with **Newline** line ending.

## Serial Commands

Send commands over Serial (`115200` baud):

- `AUTO` — Return to automatic hysteresis control
- `MANUAL` — Enable manual override mode
- `FAN ON` / `FAN OFF`
- `HEAT ON` / `HEAT OFF`
- `PUMP ON` / `PUMP OFF` (blocked if tank float indicates empty)
- `LIGHT ON` / `LIGHT OFF`

## Telemetry Format

Every `5000 ms`, a JSON status line is printed:

```json
{"mode":"AUTO","fault":0,"tank_ok":1,"temp_c":28.4,"rh":64.2,"vpd_kpa":1.38,"soil_pct":46,"light_pct":52,"fan":0,"heat":0,"pump":0,"light":0}
