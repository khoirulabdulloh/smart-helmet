// =============================================================================
//  Smart Safety Helmet — helmet firmware configuration (ESP32-C5)
//  Change the values in this file to match your site and devices.
// =============================================================================
#pragma once
#include <stdint.h>

// ----------------------------------------------------------------- Identity --
#define HELMET_ID            "H001"          // unique per helmet (used in MQTT topics)

// --------------------------------------------------------------------- Wi-Fi --
// Wi-Fi name/password are NOT stored in this file. The helmet keeps them in flash and
// gets them from (a) the watch over encrypted ESP-NOW, or (b) the setup hotspot:
// when it has no working Wi-Fi it opens "SSH-<HELMET_ID>-Setup"; connect with a phone
// and fill in the page that opens (or browse to http://192.168.4.1).
// The network MUST be 2.4 GHz (ESP-NOW to the ESP32-S3 is 2.4 GHz only).
#define SETUP_AP_PASSWORD      "helmet-setup"   // hotspot password, min. 8 characters. Change it!
#define WIFI_FAIL_TO_SETUP_MS  120000           // saved Wi-Fi not reachable this long -> setup mode
#define SETUP_RETRY_MS         300000           // in setup mode, retry the saved Wi-Fi every 5 min
#define SETUP_AP_PHASE_MS      60000            // hotspot stays on channel 1 this long (for phones)...
#define SETUP_HOP_DWELL_MS     800              // ...then sweeps channels 1-13 for the watch, this long each
#define SETUP_HOLD_MS          5000             // stay on a channel after a packet from the watch

// --------------------------------------------------------------------- MQTT --
// Default server shown on the setup page; the value saved in flash wins.
#define MQTT_HOST            "10.150.188.138"  // IP of the Control Room server PC (DHCP: may change!)
#define MQTT_PORT            1883
#define MQTT_USER            "H001"          // must match "helmets" in server/config.json
#define MQTT_PASSWORD        "ganti_password_mqtt"
#define MQTT_TOPIC_ROOT      "ssh/helmet/"   // -> ssh/helmet/H001/telemetry, etc.

// Time server (NTP). Use the local server's IP if it runs NTP, or
// "pool.ntp.org" if there is internet. If it fails, "ts" = 0 and the server
// uses its own receive time.
#define NTP_SERVER           "pool.ntp.org"

// ------------------------------------------------------------------ ESP-NOW --
// MAC address of the wrist device (ESP32-S3) paired with this helmet.
// Shown in the Safety Helmet app on the watch (Info screen) and on its serial log.
static const uint8_t WRIST_MAC[6] = {0x90, 0x70, 0x69, 0xFE, 0xA4, 0x58};

// ESP-NOW encryption keys (exactly 16 characters each). MUST be identical in the
// wrist firmware. Change them before field use.
#define ESPNOW_PMK           "SSH-PMK-key-0001"
#define ESPNOW_LMK           "SSH-LMK-key-0001"

// ---------------------------------------------------------------------- Pins --
// See docs/02-wiring.md
#define PIN_I2C_SDA          8
#define PIN_I2C_SCL          9
#define PIN_MQ2_AO           1     // ADC1_CH0, through the 10k / (15k + 3.3k) divider (32 kHz crystal not fitted)
#define PIN_BATTERY_SENSE    6     // ADC1_CH5, ONBOARD divider: BAT -> R10 200k -> GPIO6 -> R16 100k -> GND
#define PIN_DHT              4     // matches the built helmet (2026-11-16)
#define PIN_GPS_RX           24    // to ATGM336H TX
#define PIN_GPS_TX           23    // to ATGM336H RX (optional: the firmware only listens)
#define PIN_BUZZER           10    // transistor base through 1k
#define PIN_RGB_LED          27    // onboard RGB LED

// ---------------------------------------------------------- Hardware options --
#define BATTERY_SENSE_ENABLED   1      // onboard divider, always fitted on the Waveshare board
#define BATTERY_DIVIDER_RATIO   3.0f   // (R10 200k + R16 100k) / 100k, from the board schematic
#define MQ2_DIVIDER_RATIO       (28.3f / 18.3f)  // (10k + 15k + 3.3k) / (15k + 3.3k): 5 V -> 3.23 V
#define MQ2_SUPPLY_VOLT         5.0f
#define GPS_BAUD                9600
#define MPU6050_ADDR            0x68

// ------------------------------------------------------------ Intervals (ms) --
#define TELEMETRY_INTERVAL_MS     5000
#define WRIST_STATUS_INTERVAL_MS  2000
#define GAS_SAMPLE_INTERVAL_MS    1000
#define DHT_INTERVAL_MS           2000
#define BATTERY_INTERVAL_MS       10000
#define MQTT_RETRY_MS             5000

// ------------------------------------------- Alarm thresholds (initial values) --
// All thresholds MUST be calibrated during field testing.

// Fall detection (MPU6050)
#define FALL_FREEFALL_G           0.40f   // |a| below this = free fall
#define FALL_FREEFALL_MIN_MS      100     // minimum free-fall duration
#define FALL_IMPACT_G             2.50f   // impact after free fall
#define FALL_IMPACT_WINDOW_MS     1000    // time allowed for the impact after free fall
#define FALL_STILL_DELAY_MS       500     // ignore bounces right after the impact
#define FALL_STILL_WINDOW_MS      2000    // must stay still this long after the impact
#define FALL_STILL_TOLERANCE_G    0.30f   // max |a - 1g| to count as still
#define FALL_CONFIRM_TIMEOUT_MS   15000   // time for the worker to press "I'm OK"
#define IMPACT_ONLY_G             4.00f   // hard impact without a fall pattern
#define IMPACT_AUTOCLEAR_MS       30000

// Gas (MQ-2). Ratio = Rs / R0, with R0 = Rs in clean air (ratio 1.0 = clean).
#define GAS_WARMUP_MS             180000  // 3 minutes heater warm-up
#define GAS_WARNING_RATIO         0.40f
#define GAS_DANGER_RATIO          0.20f
#define GAS_CLEAR_HYSTERESIS      1.20f   // alarm clears when ratio > threshold x 1.2
#define GAS_SUSTAIN_MS            3000

// Heat stress (DHT11)
#define HEAT_INDEX_LIMIT_C        41.0f
#define HEAT_SUSTAIN_MS           60000

// Vitals (from the wrist device)
#define HR_MIN_BPM                50
#define HR_MAX_BPM                120
#define SPO2_MIN_PCT              90
#define VITAL_SUSTAIN_MS          30000
#define VITAL_STALE_MS            10000   // reset the timer when no valid data arrives

// Link and battery
#define WRIST_TIMEOUT_MS          5000
#define BATTERY_LOW_PCT           20
#define BATTERY_CRITICAL_PCT      10
