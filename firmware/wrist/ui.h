// =============================================================================
//  Antarmuka layar sentuh: halaman utama, overlay alarm, konfirmasi jatuh, SOS.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "protocol.h"

void uiBegin();
void uiUpdate(uint32_t nowMs);          // baca touch + gambar ulang bila perlu
void uiOnAlert(const AlertPkt &alert);  // dipanggil modul link saat helm mengirim ALERT
void uiShowBootMessage(const char *line1, const char *line2);
