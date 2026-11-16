// =============================================================================
//  Driver hardware internal Waveshare ESP32-S3-Touch-AMOLED-1.8:
//  I2C, IO expander TCA9554, layar AMOLED (SH8601/CO5300), touch (FT3168/CST820),
//  IMU QMI8658, PMU AXP2101.
// =============================================================================
#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>

struct TouchPoint {
  bool    pressed = false;
  int16_t x = 0;
  int16_t y = 0;
};

bool          boardBegin();               // I2C + expander + deteksi revisi + layar
Arduino_GFX  *boardCanvas();              // kanvas framebuffer (gambar di sini lalu boardFlush)
void          boardFlush();
void          boardSetBrightness(uint8_t level);
uint8_t       boardRevision();            // 1 = SH8601/FT3168, 2 = CO5300/CST820

TouchPoint    boardReadTouch();

bool          boardImuOk();
bool          boardReadAccelG(float &magG);   // |a| dalam g

uint8_t       boardBatteryPercent();      // 255 = tidak diketahui / tanpa baterai
bool          boardIsCharging();

bool          i2cProbe(uint8_t addr);
