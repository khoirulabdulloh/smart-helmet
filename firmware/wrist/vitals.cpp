#include "vitals.h"
#include <Wire.h>
#include <MAX30105.h>          // SparkFun MAX3010x (mendukung MAX30102)
#include <spo2_algorithm.h>    // algoritma Maxim: 25 sampel/detik, buffer 100 sampel
#include "config.h"
#include "board.h"
#include "wrist_state.h"

static MAX30105 s_sensor;
static bool     s_ok = false;
static uint32_t s_retryAt = 0;

// Buffer cincin sampel (25 sps)
static uint32_t s_irRing[VITAL_WINDOW_SAMPLES];
static uint32_t s_redRing[VITAL_WINDOW_SAMPLES];
static uint16_t s_head = 0;
static uint16_t s_filled = 0;
static uint16_t s_newSamples = 0;

// Buffer linear untuk algoritma
static uint32_t s_irBuf[VITAL_WINDOW_SAMPLES];
static uint32_t s_redBuf[VITAL_WINDOW_SAMPLES];

// IMU: besar percepatan selama jendela pengukuran (4 s @ 25 Hz)
static float    s_accRing[VITAL_WINDOW_SAMPLES];
static uint16_t s_accHead = 0, s_accFilled = 0;
static uint32_t s_nextAcc = 0;

// Median 5 nilai terakhir untuk meredam lonjakan
struct Median5 {
  uint8_t v[5] = {};
  uint8_t n = 0, i = 0;
  void push(uint8_t x) { v[i] = x; i = (i + 1) % 5; if (n < 5) n++; }
  void reset() { n = 0; i = 0; }
  uint8_t get() const {
    if (!n) return 0;
    uint8_t s[5];
    memcpy(s, v, n);
    for (uint8_t a = 1; a < n; a++)
      for (uint8_t b = a; b > 0 && s[b - 1] > s[b]; b--) { uint8_t t = s[b]; s[b] = s[b - 1]; s[b - 1] = t; }
    return s[n / 2];
  }
};
static Median5 s_hrMed, s_spo2Med;

static bool sensorInit() {
  if (!s_sensor.begin(Wire, I2C_SPEED_FAST, I2C_ADDR_MAX30102)) return false;
  // power LED, rata-rata 4, mode Red+IR, 100 sps (efektif 25 sps), pulse 411 us, ADC 4096
  s_sensor.setup(MAX30102_LED_POWER, 4, 2, 100, 411, 4096);
  s_head = s_filled = s_newSamples = 0;
  return true;
}

bool vitalsBegin() {
  s_ok = sensorInit();
  Serial.printf("[MAX30102] %s\n", s_ok ? "OK" : "TIDAK TERDETEKSI - cek wiring I2C");
  return s_ok;
}

bool vitalsSensorOk() { return s_ok; }

static float stillnessDeviation() {
  if (s_accFilled < VITAL_WINDOW_SAMPLES / 2) return 1.0f;   // data belum cukup
  float mean = 0;
  for (uint16_t i = 0; i < s_accFilled; i++) mean += s_accRing[i];
  mean /= s_accFilled;
  float dev = 0;
  for (uint16_t i = 0; i < s_accFilled; i++) dev += fabsf(s_accRing[i] - mean);
  return dev / s_accFilled;
}

static void computeVitals() {
  // Salin buffer cincin ke urutan kronologis
  for (uint16_t i = 0; i < VITAL_WINDOW_SAMPLES; i++) {
    uint16_t k = (s_head + i) % VITAL_WINDOW_SAMPLES;
    s_irBuf[i] = s_irRing[k];
    s_redBuf[i] = s_redRing[k];
  }
  uint64_t irSum = 0;
  for (uint16_t i = 0; i < VITAL_WINDOW_SAMPLES; i++) irSum += s_irBuf[i];
  uint32_t irMean = irSum / VITAL_WINDOW_SAMPLES;

  bool contact = irMean >= SKIN_CONTACT_IR_MIN;
  bool still = boardImuOk() ? (stillnessDeviation() < STILL_DEVIATION_G) : true;

  int32_t spo2 = 0, hr = 0;
  int8_t spo2Valid = 0, hrValid = 0;
  if (contact) {
    maxim_heart_rate_and_oxygen_saturation(s_irBuf, VITAL_WINDOW_SAMPLES, s_redBuf,
                                           &spo2, &spo2Valid, &hr, &hrValid);
  }

  bool hrOk = contact && still && hrValid && hr >= 30 && hr <= 220;
  bool spo2Ok = contact && still && spo2Valid && spo2 >= 70 && spo2 <= 100;
  if (hrOk) s_hrMed.push((uint8_t)hr);
  if (spo2Ok) s_spo2Med.push((uint8_t)spo2);
  if (!contact) { s_hrMed.reset(); s_spo2Med.reset(); }

  g_wrist.irLevel = irMean;
  g_wrist.contact = contact;
  g_wrist.still = still;
  g_wrist.measuring = false;
  g_wrist.valid = hrOk;
  g_wrist.bpm = hrOk ? s_hrMed.get() : (contact ? g_wrist.bpm : 0);
  g_wrist.spo2 = spo2Ok ? s_spo2Med.get() : 0;
}

void vitalsUpdate(uint32_t now) {
  // IMU 25 Hz untuk deteksi tangan diam
  if (now >= s_nextAcc) {
    s_nextAcc = now + 40;
    float g;
    if (boardReadAccelG(g)) {
      s_accRing[s_accHead] = g;
      s_accHead = (s_accHead + 1) % VITAL_WINDOW_SAMPLES;
      if (s_accFilled < VITAL_WINDOW_SAMPLES) s_accFilled++;
    }
  }

  if (!s_ok) {
    if (now >= s_retryAt) { s_retryAt = now + 5000; s_ok = sensorInit(); }
    g_wrist.contact = false;
    g_wrist.valid = false;
    g_wrist.bpm = g_wrist.spo2 = 0;
    return;
  }

  s_sensor.check();
  while (s_sensor.available()) {
    s_redRing[s_head] = s_sensor.getFIFORed();
    s_irRing[s_head] = s_sensor.getFIFOIR();
    s_sensor.nextSample();
    s_head = (s_head + 1) % VITAL_WINDOW_SAMPLES;
    if (s_filled < VITAL_WINDOW_SAMPLES) s_filled++;
    s_newSamples++;
  }

  if (s_filled < VITAL_WINDOW_SAMPLES) {
    g_wrist.measuring = true;
    return;
  }
  // Hitung ulang tiap 25 sampel baru (1 detik), jendela 4 detik
  if (s_newSamples >= 25) {
    s_newSamples = 0;
    computeVitals();
  }
}
