// =============================================================================
//  ESP-NOW ke helm: pencarian channel, heartbeat, vital, SOS, konfirmasi jatuh.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

// Dipanggil saat helm mengirim ALERT (untuk UI: tampilkan overlay / layar jatuh)
typedef void (*AlertCallback)(const AlertPkt &alert);

bool linkBegin(AlertCallback onAlert);
void linkUpdate(uint32_t nowMs);
void linkSendSos();          // mulai kirim SOS (diulang sampai ACK)
void linkSendFallCancel();   // "Saya OK" (diulang sampai ACK)
