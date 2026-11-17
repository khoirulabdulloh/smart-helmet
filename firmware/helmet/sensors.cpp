#include "sensors.h"
#include "serial_log.h"
#include <Wire.h>
#include <DHT.h>
#include <TinyGPSPlus.h>
#include <Preferences.h>
#include "config.h"
#include "app_state.h"

// ============================================================== MPU6050 =====
static bool     s_mpuOk = false;
static uint32_t s_mpuRetryAt = 0;

static bool mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool mpuInit() {
  // PWR_MGMT_1: wake from sleep, clock from gyro X
  if (!mpuWrite(0x6B, 0x01)) return false;
  delay(10);
  mpuWrite(0x1A, 0x03);   // CONFIG: DLPF ~44 Hz
  mpuWrite(0x19, 0x09);   // SMPLRT_DIV: 1 kHz / (1+9) = 100 Hz
  mpuWrite(0x1C, 0x10);   // ACCEL_CONFIG: ±8 g (4096 LSB/g)
  mpuWrite(0x1B, 0x08);   // GYRO_CONFIG: ±500 °/s
  return true;
}

// Reads the total acceleration magnitude |a| in g. Returns false on failure.
static bool mpuReadAccelMagnitude(float &magG) {
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU6050_ADDR, (uint8_t)6) != 6) return false;
  int16_t ax = (Wire.read() << 8) | Wire.read();
  int16_t ay = (Wire.read() << 8) | Wire.read();
  int16_t az = (Wire.read() << 8) | Wire.read();
  const float k = 1.0f / 4096.0f;
  float x = ax * k, y = ay * k, z = az * k;
  magG = sqrtf(x * x + y * y + z * z);
  return true;
}

// ======================================================== Fall detector ======
enum FallPhase : uint8_t { FP_IDLE, FP_FREEFALL, FP_WAIT_IMPACT, FP_SETTLE, FP_STILL_CHECK };

static FallPhase s_phase = FP_IDLE;
static uint32_t  s_phaseStart = 0;
static uint32_t  s_freefallStart = 0;
static float     s_peakG = 0;
static uint32_t  s_impactOnlyCooldownUntil = 0;

static FallEvent fallDetectorStep(float g, uint32_t now) {
  FallEvent evt;

  switch (s_phase) {
    case FP_IDLE:
      if (g < FALL_FREEFALL_G) {
        s_phase = FP_FREEFALL;
        s_freefallStart = now;
      } else if (g > IMPACT_ONLY_G && now >= s_impactOnlyCooldownUntil) {
        // Head struck hard without a preceding free fall
        evt.type = FALL_EVT_IMPACT;
        evt.peakG = g;
        s_impactOnlyCooldownUntil = now + 5000;
      }
      break;

    case FP_FREEFALL:
      if (g >= FALL_FREEFALL_G) {
        if (now - s_freefallStart >= FALL_FREEFALL_MIN_MS) {
          s_phase = FP_WAIT_IMPACT;      // free fall long enough, wait for the impact
          s_phaseStart = now;
          s_peakG = g;
          if (g > FALL_IMPACT_G) {       // impact on this very sample
            s_phase = FP_SETTLE;
            s_phaseStart = now;
          }
        } else {
          s_phase = FP_IDLE;             // too short, not a fall
        }
      }
      break;

    case FP_WAIT_IMPACT:
      if (g > FALL_IMPACT_G) {
        s_peakG = g;
        s_phase = FP_SETTLE;
        s_phaseStart = now;
      } else if (now - s_phaseStart > FALL_IMPACT_WINDOW_MS) {
        s_phase = FP_IDLE;
      }
      break;

    case FP_SETTLE:                      // ignore bounces right after the impact
      if (g > s_peakG) s_peakG = g;
      if (now - s_phaseStart >= FALL_STILL_DELAY_MS) {
        s_phase = FP_STILL_CHECK;
        s_phaseStart = now;
      }
      break;

    case FP_STILL_CHECK:
      if (fabsf(g - 1.0f) > FALL_STILL_TOLERANCE_G) {
        s_phase = FP_IDLE;               // worker moves again -> not a serious fall
      } else if (now - s_phaseStart >= FALL_STILL_WINDOW_MS) {
        evt.type = FALL_EVT_FALL;
        evt.peakG = s_peakG;
        s_phase = FP_IDLE;
      }
      break;
  }
  return evt;
}

// ===================================================== MPU monitor (`mpu`) =====
// Serial command `mpu`: for MPU_MONITOR_MS print |a| (min / max per 250 ms) and the
// fall-detector phase, so a test shows how close a movement came to the thresholds.
#define MPU_MONITOR_MS 30000
static volatile bool s_mpuMonRequest = false;
static bool     s_mpuMonActive = false;
static uint32_t s_mpuMonStart = 0, s_mpuMonNext = 0;
static float    s_mpuWinMin = 99, s_mpuWinMax = 0, s_mpuAllMin = 99, s_mpuAllMax = 0;
static FallPhase s_mpuLastPhase = FP_IDLE;

static const char *fallPhaseName(FallPhase p) {
  switch (p) {
    case FP_IDLE:         return "idle";
    case FP_FREEFALL:     return "FREEFALL";
    case FP_WAIT_IMPACT:  return "wait-impact";
    case FP_SETTLE:       return "settle";
    case FP_STILL_CHECK:  return "still-check";
  }
  return "?";
}

static void mpuMonitorStep(float g, uint32_t now) {
  if (s_mpuMonRequest) {
    s_mpuMonRequest = false;
    s_mpuMonActive = true;
    s_mpuMonStart = now;
    s_mpuMonNext = now + 250;
    s_mpuWinMin = s_mpuAllMin = 99;
    s_mpuWinMax = s_mpuAllMax = 0;
    s_mpuLastPhase = s_phase;
    Serial.printf("[MPU] monitor %d s: freefall < %.2f g (>= %d ms), impact > %.2f g, hard impact > %.2f g\n",
                  MPU_MONITOR_MS / 1000, FALL_FREEFALL_G, FALL_FREEFALL_MIN_MS, FALL_IMPACT_G, IMPACT_ONLY_G);
  }
  if (!s_mpuMonActive) return;

  if (g < s_mpuWinMin) s_mpuWinMin = g;
  if (g > s_mpuWinMax) s_mpuWinMax = g;
  if (g < s_mpuAllMin) s_mpuAllMin = g;
  if (g > s_mpuAllMax) s_mpuAllMax = g;
  if (s_phase != s_mpuLastPhase) {
    Serial.printf("[MPU] %6lu ms  phase %s -> %s  (g %.2f)\n", (unsigned long)(now - s_mpuMonStart),
                  fallPhaseName(s_mpuLastPhase), fallPhaseName(s_phase), g);
    s_mpuLastPhase = s_phase;
  }
  if (now >= s_mpuMonNext) {
    // Quiet at rest (|a| stays near 1 g): print only when something moved
    if (s_mpuWinMin < 0.8f || s_mpuWinMax > 1.3f) {
      Serial.printf("[MPU] %6lu ms  g min %.2f  max %.2f  phase %s\n", (unsigned long)(now - s_mpuMonStart),
                    s_mpuWinMin, s_mpuWinMax, fallPhaseName(s_phase));
    }
    s_mpuWinMin = 99; s_mpuWinMax = 0;
    s_mpuMonNext = now + 250;
  }
  if (now - s_mpuMonStart >= MPU_MONITOR_MS) {
    s_mpuMonActive = false;
    Serial.printf("[MPU] monitor done: lowest %.2f g, highest %.2f g\n", s_mpuAllMin, s_mpuAllMax);
  }
}

// ================================================================= MQ-2 =====
static Preferences s_prefs;
static float    s_gasR0 = NAN;              // Rs in clean air (relative to RL)
static float    s_gasRsEma = NAN;
static volatile bool s_calRequest = false;
static uint8_t  s_calCount = 0;
static float    s_calSum = 0;
static uint32_t s_nextGas = 0;

static uint32_t readMilliVoltsAvg(uint8_t pin, uint8_t n) {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < n; i++) sum += analogReadMilliVolts(pin);
  return sum / n;
}

static void gasUpdate(uint32_t now) {
  uint32_t mvAdc = readMilliVoltsAvg(PIN_MQ2_AO, 8);
  float vout = (mvAdc / 1000.0f) * MQ2_DIVIDER_RATIO;
  if (vout < 0.01f) vout = 0.01f;
  float rs = (MQ2_SUPPLY_VOLT - vout) / vout;   // Rs / RL
  s_gasRsEma = isnan(s_gasRsEma) ? rs : (0.8f * s_gasRsEma + 0.2f * rs);

  bool warm = now >= GAS_WARMUP_MS;

  // R0 calibration: average of 10 samples (10 s) once the heater is warm
  if (warm && (s_calRequest || isnan(s_gasR0))) {
    s_calSum += s_gasRsEma;
    if (++s_calCount >= 10) {
      s_gasR0 = s_calSum / s_calCount;
      s_prefs.putFloat("gasR0", s_gasR0);
      Serial.printf("[GAS] R0 calibration done: %.3f (must be done in clean air)\n", s_gasR0);
      s_calRequest = false;
      s_calCount = 0;
      s_calSum = 0;
    }
  }

  float ratio = NAN;
  GasLevel level = GAS_WARMUP;
  if (warm && !isnan(s_gasR0) && s_gasR0 > 0) {
    ratio = s_gasRsEma / s_gasR0;
    if (ratio <= GAS_DANGER_RATIO)       level = GAS_LEVEL_DANGER;
    else if (ratio <= GAS_WARNING_RATIO) level = GAS_LEVEL_WARNING;
    else                                 level = GAS_NORMAL;
  }

  StateLock lock;
  g_state.gasRawMv = (uint16_t)(vout * 1000.0f);
  g_state.gasRatio = ratio;
  g_state.gasLevel = level;
}

// ================================================================ DHT11 =====
static DHT      s_dht(PIN_DHT, DHT11);
static uint32_t s_nextDht = 0;

static void dhtUpdate() {
  float h = s_dht.readHumidity();
  float t = s_dht.readTemperature();
  if (isnan(h) || isnan(t)) return;          // keep the previous value if the read fails
  float hi = s_dht.computeHeatIndex(t, h, false);
  StateLock lock;
  g_state.tempC = t;
  g_state.humidity = h;
  g_state.heatIndexC = hi;
}

// ============================================================== GPS =========
static TinyGPSPlus s_gps;
static uint32_t    s_nextGpsPublish = 0;

static void gpsUpdate(uint32_t now) {
  while (Serial1.available()) s_gps.encode(Serial1.read());
  if (now < s_nextGpsPublish) return;
  s_nextGpsPublish = now + 1000;

  bool fix = s_gps.location.isValid() && s_gps.location.age() < 3000;
  StateLock lock;
  g_state.gpsFix = fix;
  g_state.sats = s_gps.satellites.isValid() ? s_gps.satellites.value() : 0;
  if (fix) {
    g_state.lat = s_gps.location.lat();
    g_state.lon = s_gps.location.lng();
  }
}

// ============================================================ Battery =======
static uint32_t s_nextBattery = 0;

static uint8_t lipoPercent(float v) {
  static const float table[][2] = {
    {4.20f, 100}, {4.10f, 90}, {4.00f, 78}, {3.90f, 63}, {3.80f, 48},
    {3.70f, 32},  {3.60f, 18}, {3.50f, 8},  {3.40f, 3},  {3.30f, 0}};
  const int n = sizeof(table) / sizeof(table[0]);
  if (v >= table[0][0]) return 100;
  if (v <= table[n - 1][0]) return 0;
  for (int i = 1; i < n; i++) {
    if (v >= table[i][0]) {
      float f = (v - table[i][0]) / (table[i - 1][0] - table[i][0]);
      return (uint8_t)(table[i][1] + f * (table[i - 1][1] - table[i][1]));
    }
  }
  return 0;
}

static void batteryUpdate() {
#if BATTERY_SENSE_ENABLED
  float v = readMilliVoltsAvg(PIN_BATTERY_SENSE, 16) / 1000.0f * BATTERY_DIVIDER_RATIO;
  StateLock lock;
  g_state.batteryV = v;
  g_state.batteryPct = lipoPercent(v);
#endif
}

// ============================================================== Public =======
static void printDiag();
static volatile bool s_diagRequest = false;

void sensorsBegin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  s_mpuOk = mpuInit();
  Serial.printf("[MPU] %s\n", s_mpuOk ? "OK" : "NOT DETECTED - check I2C wiring");

  analogReadResolution(12);
  pinMode(PIN_MQ2_AO, INPUT);
#if BATTERY_SENSE_ENABLED
  pinMode(PIN_BATTERY_SENSE, INPUT);
#endif

  s_prefs.begin("helmet", false);
  s_gasR0 = s_prefs.getFloat("gasR0", NAN);
  if (isnan(s_gasR0)) {
    Serial.println("[GAS] R0 not calibrated yet: auto-calibration after the 3-minute warm-up.");
    Serial.println("[GAS] Make sure the helmet is in CLEAN AIR at that time.");
  } else {
    Serial.printf("[GAS] Stored R0: %.3f\n", s_gasR0);
  }

  s_dht.begin();
  Serial1.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
}

FallEvent sensorsUpdate(uint32_t now) {
  FallEvent evt;

  if (s_mpuOk) {
    float g;
    if (mpuReadAccelMagnitude(g)) {
      evt = fallDetectorStep(g, now);
      mpuMonitorStep(g, now);
      if (evt.type != FALL_EVT_NONE) {
        StateLock lock;
        g_state.lastImpactG = evt.peakG;
      }
    } else {
      s_mpuOk = false;
      s_mpuRetryAt = now + 5000;
      LOG_PRINTLN("[MPU] read failed, retrying in 5 s");
    }
  } else if (now >= s_mpuRetryAt) {
    s_mpuOk = mpuInit();
    s_mpuRetryAt = now + 5000;
  }

  gpsUpdate(now);
  if (s_diagRequest) { s_diagRequest = false; printDiag(); }

  if (now >= s_nextGas)     { s_nextGas = now + GAS_SAMPLE_INTERVAL_MS; gasUpdate(now); }
  if (now >= s_nextDht)     { s_nextDht = now + DHT_INTERVAL_MS;        dhtUpdate(); }
  if (now >= s_nextBattery) { s_nextBattery = now + BATTERY_INTERVAL_MS; batteryUpdate(); }

  return evt;
}

// =========================================================== Diagnostics ====
static void printDiag() {
  Serial.println("============ HELMET DIAGNOSTICS ============");
  // GPS: is any NMEA data arriving on UART1?
  Serial.printf("GPS  : chars %lu, sentences ok %lu, checksum fail %lu, with fix %lu, sats %s\n",
                (unsigned long)s_gps.charsProcessed(), (unsigned long)s_gps.passedChecksum(),
                (unsigned long)s_gps.failedChecksum(), (unsigned long)s_gps.sentencesWithFix(),
                s_gps.satellites.isValid() ? String(s_gps.satellites.value()).c_str() : "unknown");
  if (s_gps.charsProcessed() == 0)
    Serial.printf("       -> no data: check GPS TX -> GPIO%d, GPS RX -> GPIO%d, 3V3/GND, %d baud\n",
                  PIN_GPS_RX, PIN_GPS_TX, GPS_BAUD);
  else if (s_gps.passedChecksum() == 0)
    Serial.println("       -> data but no valid sentence: wrong baud rate or noise");
  else if (s_gps.sentencesWithFix() == 0)
    Serial.println("       -> module OK, no fix yet: needs open sky (first fix can take minutes)");

  // DHT11: one forced read
  bool ok = s_dht.read(true);
  float h = s_dht.readHumidity(), t = s_dht.readTemperature();
  Serial.printf("DHT11: pin GPIO%d read %s, temp %.1f C, humidity %.0f %%, line level now %d\n",
                PIN_DHT, ok ? "OK" : "FAILED", t, h, digitalRead(PIN_DHT));
  if (!ok)
    Serial.println("       -> check DATA pin, 3V3/GND, and a 10k pull-up DATA -> 3V3 (3-pin modules have one)");

  // Raw ADC
  uint32_t bat = readMilliVoltsAvg(PIN_BATTERY_SENSE, 16), gas = readMilliVoltsAvg(PIN_MQ2_AO, 16);
  Serial.printf("ADC  : GPIO%d (battery divider) %lu mV -> battery %.2f V | GPIO%d (MQ-2) %lu mV\n",
                PIN_BATTERY_SENSE, (unsigned long)bat, bat / 1000.0f * BATTERY_DIVIDER_RATIO,
                PIN_MQ2_AO, (unsigned long)gas);
  if (bat < 50)
    Serial.println("       -> ~0 V at the divider: battery not connected/switched on, or the top 100k not on battery +");

  // I2C scan
  Serial.printf("I2C  : SDA GPIO%d, SCL GPIO%d, found:", PIN_I2C_SDA, PIN_I2C_SCL);
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); found++; }
  }
  Serial.println(found ? "" : " none");
  Serial.println("=============================================");
}

void  sensorsRequestDiag() { s_diagRequest = true; }
void  sensorsRequestMpuMonitor() { s_mpuMonRequest = true; }
void  sensorsRequestGasCalibration() { s_calRequest = true; s_calCount = 0; s_calSum = 0; }
float sensorsGasR0()  { return s_gasR0; }
bool  sensorsMpuOk()  { return s_mpuOk; }
