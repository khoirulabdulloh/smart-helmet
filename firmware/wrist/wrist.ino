// =============================================================================
//  Smart Safety Helmet — firmware perangkat pergelangan tangan
//  Board : Waveshare ESP32-S3-Touch-AMOLED-1.8 (revisi SH8601/FT3168 atau CO5300/CST820)
//  Sensor: MAX30102 (BPM & SpO2) di bus I2C board
//  Peran : mengukur vital, menampilkan status & alarm helm, tombol SOS,
//          konfirmasi "Saya OK" saat jatuh. Hanya berkomunikasi dengan helm (ESP-NOW).
// =============================================================================
#include <Arduino.h>
#include "config.h"
#include "wrist_state.h"
#include "board.h"
#include "vitals.h"
#include "link.h"
#include "ui.h"

WristState g_wrist;

static void printInfo() {
  Serial.println("------------------------------------------------");
  Serial.printf("Helm %s (ch %u)  SOS %d\n", g_wrist.linked ? "TERHUBUNG" : "--", g_wrist.channel, g_wrist.sos);
  Serial.printf("BPM %u  SpO2 %u  valid %d  kontak %d  diam %d  IR %lu\n", g_wrist.bpm, g_wrist.spo2,
                g_wrist.valid, g_wrist.contact, g_wrist.still, (unsigned long)g_wrist.irLevel);
  Serial.printf("Baterai %u %%  charging %d  revisi board %u\n", g_wrist.battery, g_wrist.charging,
                boardRevision());
  Serial.println("------------------------------------------------");
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Smart Safety Helmet - Pergelangan ===");

  if (!boardBegin()) Serial.println("[BOARD] ada komponen board yang gagal - cek log di atas");
  uiShowBootMessage("Memulai sensor...", "");

  vitalsBegin();
  bool linkOk = linkBegin(uiOnAlert);
  uiShowBootMessage(vitalsSensorOk() ? "MAX30102 OK" : "MAX30102 tidak terdeteksi",
                    linkOk ? "Mencari helm..." : "HELMET_MAC belum diisi");
  delay(1200);
  uiBegin();
}

void loop() {
  uint32_t now = millis();

  vitalsUpdate(now);
  linkUpdate(now);

  static uint32_t nextPower = 0;
  if (now >= nextPower) {
    nextPower = now + 5000;
    g_wrist.battery = boardBatteryPercent();
    g_wrist.charging = boardIsCharging();
  }

  uiUpdate(now);

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd == "info") printInfo();
    else if (cmd == "sos") linkSendSos();
    else if (cmd.length()) Serial.println("Perintah: info | sos");
  }
  delay(2);
}
