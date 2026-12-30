#include <DHT.h>
#include <math.h>

#define DHTPIN 2
#define DHTTYPE DHT22

#define SOIL_PIN A0
#define LDR_PIN  A1
#define TANK_FLOAT_PIN 3

#define PIN_FAN   7
#define PIN_HEAT  8
#define PIN_PUMP  6
#define PIN_LIGHT 9

// Set to true for typical Active-LOW relay boards; false for MOSFET/Active-HIGH
const bool RELAY_ACTIVE_LOW = true;

// Soil calibration (adjust to your capacitive sensor in air vs. water)
const int SOIL_DRY_RAW = 3100; // or ~820 on 10-bit ADC
const int SOIL_WET_RAW = 1200; // or ~350 on 10-bit ADC

// Control targets with hysteresis (prevents rapid ON/OFF relay chattering)
float TEMP_FAN_ON = 30.0, TEMP_FAN_OFF = 27.5;
float TEMP_HEAT_ON = 17.0, TEMP_HEAT_OFF = 19.5;
int   SOIL_PUMP_ON = 35, SOIL_PUMP_OFF = 55;
int   LIGHT_ON_PCT = 25, LIGHT_OFF_PCT = 40;

// Safety timers (ms)
const unsigned long SENSOR_INTERVAL_MS   = 2500;
const unsigned long TELEMETRY_INTERVAL_MS = 5000;
const unsigned long PUMP_MAX_RUN_MS      = 15000; // 15s pulse max
const unsigned long PUMP_COOLDOWN_MS     = 60000; // 60s rest between pulses
const unsigned long MIN_FAN_RUN_MS       = 10000;

enum ControlMode { MODE_AUTO, MODE_MANUAL };
ControlMode mode = MODE_AUTO;

bool fanState = false;
bool heatState = false;
bool pumpState = false;
bool lightState = false;
bool tankOk = true;
bool sensorFault = false;

float tempC = NAN, humidityRH = NAN, vpdKpa = NAN;
int soilPct = 0, lightPct = 0;

unsigned long lastSensorMs = 0;
unsigned long lastTelemetryMs = 0;
unsigned long pumpStartMs = 0;
unsigned long pumpStopMs = 0;
unsigned long fanStartMs = 0;

DHT dht(DHTPIN, DHTTYPE);

void writeActuator(uint8_t pin, bool on) {
  if (pin == PIN_LIGHT && !RELAY_ACTIVE_LOW) {
    analogWrite(pin, on ? 200 : 0); // soft PWM dim if using MOSFET
    return;
  }
  uint8_t level = RELAY_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW);
  digitalWrite(pin, level);
}

int readAveragedAnalog(uint8_t pin, uint8_t samples = 12) {
  long sum = 0;
  for (uint8_t i = 0; i < samples; i++) {
    sum += analogRead(pin);
    delayMicroseconds(200);
  }
  return (int)(sum / samples);
}

// Saturation Vapor Pressure (Tetens) & VPD in kPa
float computeVpdKpa(float t, float rh) {
  float svp = 0.61078f * exp((17.27f * t) / (t + 237.3f));
  float avp = svp * (rh / 100.0f);
  float vpd = svp - avp;
  return (vpd < 0.0f) ? 0.0f : vpd;
}

void readSensors() {
  float h = dht.readHumidity();
  float t = dht.readTemperature();

  if (isnan(h) || isnan(t) || h < 0 || h > 100 || t < -20 || t > 70) {
    sensorFault = true;
  } else {
    sensorFault = false;
    humidityRH = h;
    tempC = t;
    vpdKpa = computeVpdKpa(tempC, humidityRH);
  }

  int soilRaw = readAveragedAnalog(SOIL_PIN);
  long mappedSoil = map(soilRaw, SOIL_DRY_RAW, SOIL_WET_RAW, 0, 100);
  soilPct = (int)constrain(mappedSoil, 0, 100);

  int ldrRaw = readAveragedAnalog(LDR_PIN);
  // Assuming ADC max 1023 for Uno/Nano; adjust if using 12-bit MCU
  lightPct = (int)constrain(map(ldrRaw, 0, 1023, 0, 100), 0, 100);

  tankOk = (digitalRead(TANK_FLOAT_PIN) == HIGH);
}

void applyAutoControl(unsigned long now) {
  // Fail-safe: if DHT fails, stop heater & pump; keep fan ON for safety
  if (sensorFault) {
    heatState = false;
    pumpState = false;
    fanState = true;
    return;
  }

  // Fan control (temperature OR high humidity, with min runtime)
  if (!fanState && (tempC >= TEMP_FAN_ON || humidityRH >= 85.0f)) {
    fanState = true;
    fanStartMs = now;
  } else if (fanState && (now - fanStartMs >= MIN_FAN_RUN_MS)) {
    if (tempC <= TEMP_FAN_OFF && humidityRH <= 75.0f) {
      fanState = false;
    }
  }

  // Heater control (never run simultaneously with cooling fan)
  if (fanState) {
    heatState = false;
  } else if (!heatState && tempC <= TEMP_HEAT_ON) {
    heatState = true;
  } else if (heatState && tempC >= TEMP_HEAT_OFF) {
    heatState = false;
  }

  // Grow light control
  if (!lightState && lightPct <= LIGHT_ON_PCT) {
    lightState = true;
  } else if (lightState && lightPct >= LIGHT_OFF_PCT) {
    lightState = false;
  }

  // Irrigation pump control (dry-run + pulse + cooldown protection)
  if (!tankOk) {
    if (pumpState) {
      pumpState = false;
      pumpStopMs = now;
    }
  } else if (pumpState) {
    if (soilPct >= SOIL_PUMP_OFF || (now - pumpStartMs >= PUMP_MAX_RUN_MS)) {
      pumpState = false;
      pumpStopMs = now;
    }
  } else {
    bool cooldownDone = (pumpStopMs == 0) || (now - pumpStopMs >= PUMP_COOLDOWN_MS);
    if (cooldownDone && soilPct <= SOIL_PUMP_ON) {
      pumpState = true;
      pumpStartMs = now;
    }
  }
}

void syncOutputs() {
  writeActuator(PIN_FAN, fanState);
  writeActuator(PIN_HEAT, heatState);
  writeActuator(PIN_PUMP, pumpState);
  writeActuator(PIN_LIGHT, lightState);
}

void handleSerialCommands() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  cmd.toUpperCase();

  if (cmd == "AUTO") {
    mode = MODE_AUTO;
    Serial.println(F("{\"ok\":\"mode_auto\"}"));
  } else if (cmd == "MANUAL") {
    mode = MODE_MANUAL;
    Serial.println(F("{\"ok\":\"mode_manual\"}"));
  } else if (mode == MODE_MANUAL) {
    if (cmd == "FAN ON") fanState = true;
    else if (cmd == "FAN OFF") fanState = false;
    else if (cmd == "HEAT ON") heatState = true;
    else if (cmd == "HEAT OFF") heatState = false;
    else if (cmd == "PUMP ON") { if (tankOk) { pumpState = true; pumpStartMs = millis(); } }
    else if (cmd == "PUMP OFF") pumpState = false;
    else if (cmd == "LIGHT ON") lightState = true;
    else if (cmd == "LIGHT OFF") lightState = false;
    syncOutputs();
  }
}

void sendTelemetry() {
  Serial.print(F("{\"mode\":\""));
  Serial.print(mode == MODE_AUTO ? F("AUTO") : F("MANUAL"));
  Serial.print(F("\",\"fault\":"));
  Serial.print(sensorFault ? 1 : 0);
  Serial.print(F(",\"tank_ok\":"));
  Serial.print(tankOk ? 1 : 0);
  Serial.print(F(",\"temp_c\":"));
  Serial.print(isnan(tempC) ? -1.0f : tempC, 1);
  Serial.print(F(",\"rh\":"));
  Serial.print(isnan(humidityRH) ? -1.0f : humidityRH, 1);
  Serial.print(F(",\"vpd_kpa\":"));
  Serial.print(isnan(vpdKpa) ? -1.0f : vpdKpa, 2);
  Serial.print(F(",\"soil_pct\":"));
  Serial.print(soilPct);
  Serial.print(F(",\"light_pct\":"));
  Serial.print(lightPct);
  Serial.print(F(",\"fan\":"));
  Serial.print(fanState ? 1 : 0);
  Serial.print(F(",\"heat\":"));
  Serial.print(heatState ? 1 : 0);
  Serial.print(F(",\"pump\":"));
  Serial.print(pumpState ? 1 : 0);
  Serial.print(F(",\"light\":"));
  Serial.print(lightState ? 1 : 0);
  Serial.println(F("}"));
}

void setup() {
  Serial.begin(115200);
  pinMode(TANK_FLOAT_PIN, INPUT_PULLUP);
  pinMode(PIN_FAN, OUTPUT);
  pinMode(PIN_HEAT, OUTPUT);
  pinMode(PIN_PUMP, OUTPUT);
  pinMode(PIN_LIGHT, OUTPUT);

  syncOutputs();
  dht.begin();
  readSensors();
}

void loop() {
  unsigned long now = millis();
  handleSerialCommands();

  if (now - lastSensorMs >= SENSOR_INTERVAL_MS) {
    lastSensorMs = now;
    readSensors();
    if (mode == MODE_AUTO) {
      applyAutoControl(now);
    }
    syncOutputs();
  }

  if (now - lastTelemetryMs >= TELEMETRY_INTERVAL_MS) {
    lastTelemetryMs = now;
    sendTelemetry();
  }
}
