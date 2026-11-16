// =============================================================================
//  State perangkat pergelangan. Semua modul berjalan di loop() yang sama
//  (satu task), jadi tidak perlu mutex. Callback ESP-NOW hanya mengisi antrian.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

enum SosState : uint8_t { SOS_IDLE, SOS_SENDING, SOS_SENT };

struct WristState {
  // --- Vital (modul vitals)
  uint8_t  bpm = 0;
  uint8_t  spo2 = 0;
  bool     contact = false;     // sensor menempel kulit
  bool     still = false;       // tangan diam selama jendela pengukuran
  bool     valid = false;       // bpm dapat dipercaya
  bool     measuring = false;   // buffer pertama belum penuh
  uint32_t irLevel = 0;

  // --- Daya
  uint8_t  battery = 255;
  bool     charging = false;

  // --- Link ke helm (modul link)
  bool     linked = false;
  uint8_t  channel = 0;
  uint32_t lastRxMs = 0;

  // --- Status dari helm
  bool      haveStatus = false;
  StatusPkt status = {};

  // --- Alarm dari helm
  AlarmState alarmState[ALARM_COUNT] = {};
  int16_t    alarmValueX10[ALARM_COUNT] = {};
  uint8_t    fallCountdown = 0;

  // --- SOS & konfirmasi jatuh
  SosState sos = SOS_IDLE;
  bool     fallCancelPending = false;   // "Saya OK" sedang dikirim, menunggu ACK
};

extern WristState g_wrist;
