// =============================================================================
//  Helmet sensors: MPU6050 (fall/impact), MQ-2, DHT11, ATGM336H, battery
// =============================================================================
#pragma once
#include <Arduino.h>

enum FallEventType : uint8_t {
  FALL_EVT_NONE   = 0,
  FALL_EVT_FALL   = 1,   // free fall -> impact -> still pattern
  FALL_EVT_IMPACT = 2,   // hard impact without a fall pattern
};

struct FallEvent {
  FallEventType type = FALL_EVT_NONE;
  float peakG = 0;
};

void      sensorsBegin();
// Called every 10 ms from the sensor task. Returns a fall/impact event, if any.
FallEvent sensorsUpdate(uint32_t nowMs);

// Calibrate MQ-2 R0 in clean air (runs on the next gas samples).
void      sensorsRequestGasCalibration();
float     sensorsGasR0();
bool      sensorsMpuOk();
// Print hardware diagnostics (GPS data flow, one DHT read, raw ADC, I2C scan).
// Runs inside the sensor task on its next cycle, so it does not race with normal reads.
void      sensorsRequestDiag();
// Serial command `mpu`: 30 s monitor of |a| and the fall-detector phase (for testing thresholds).
void      sensorsRequestMpuMonitor();
