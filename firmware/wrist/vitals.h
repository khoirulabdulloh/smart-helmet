// =============================================================================
//  BPM & SpO2 dari MAX30102 + validasi gerakan dengan IMU onboard.
// =============================================================================
#pragma once
#include <Arduino.h>

bool vitalsBegin();
void vitalsUpdate(uint32_t nowMs);   // panggil sesering mungkin dari loop()
bool vitalsSensorOk();
