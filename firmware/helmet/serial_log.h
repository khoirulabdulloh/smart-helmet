// Background log lines of the helmet are off by default; the serial command `log on` / `log off` toggles them.
// Answers to a command (info, status, wifi, diag, mpu, ...) are always printed with Serial directly.
#pragma once
#include <Arduino.h>

extern volatile bool g_serialLog;

#define LOG_PRINTF(...) do { if (g_serialLog) Serial.printf(__VA_ARGS__); } while (0)
#define LOG_PRINTLN(x)  do { if (g_serialLog) Serial.println(x); } while (0)
