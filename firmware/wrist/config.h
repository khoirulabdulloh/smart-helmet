// =============================================================================
//  Smart Safety Helmet — konfigurasi firmware pergelangan (ESP32-S3 AMOLED 1.8")
// =============================================================================
#pragma once
#include <stdint.h>

// ------------------------------------------------------------------ ESP-NOW --
// MAC helm pasangan (dicetak di Serial Monitor helm: "MAC helm ...").
static const uint8_t HELMET_MAC[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

// Kunci enkripsi: HARUS sama persis dengan firmware helm (tepat 16 karakter).
#define ESPNOW_PMK           "SSH-PMK-key-0001"
#define ESPNOW_LMK           "SSH-LMK-key-0001"

#define HEARTBEAT_INTERVAL_MS   1000
#define VITALS_INTERVAL_MS      2000
#define LINK_TIMEOUT_MS         5000    // tanpa paket dari helm -> cari ulang channel
#define SCAN_DWELL_MS           150     // lama menunggu ACK di tiap channel
#define SCAN_MAX_CHANNEL        13
#define SOS_RETRY_MS            500

// ------------------------------------------------------------------- Board --
// 0 = deteksi otomatis dari chip touch, 1 = revisi awal (SH8601 + FT3168),
// 2 = revisi V2 (CO5300 + CST820)
#define BOARD_REVISION          0

// Pin internal board (dari pin_config.h contoh resmi Waveshare)
#define PIN_I2C_SDA             15
#define PIN_I2C_SCL             14
#define PIN_LCD_CS              12
#define PIN_LCD_SCLK            11
#define PIN_LCD_SDIO0           4
#define PIN_LCD_SDIO1           5
#define PIN_LCD_SDIO2           6
#define PIN_LCD_SDIO3           7
#define LCD_WIDTH               368
#define LCD_HEIGHT              448

#define I2C_ADDR_EXPANDER       0x20    // TCA9554
#define I2C_ADDR_TOUCH_FT3168   0x38
#define I2C_ADDR_TOUCH_CST820   0x15
#define I2C_ADDR_PMU            0x34    // AXP2101
#define I2C_ADDR_MAX30102       0x57

// ------------------------------------------------------------------ Layar --
#define BRIGHTNESS_ACTIVE       200
#define BRIGHTNESS_DIM          40
#define DIM_AFTER_MS            20000   // redup jika tidak disentuh (hemat baterai, cegah burn-in)

// ---------------------------------------------------------------- Vital ----
#define MAX30102_LED_POWER      0x3C    // arus LED (0x00-0xFF). Naikkan jika sinyal lemah di kulit gelap
#define SKIN_CONTACT_IR_MIN     30000   // IR di bawah ini = sensor tidak menempel kulit
#define STILL_DEVIATION_G       0.06f   // rata-rata |a - rata2| maksimum agar tangan dianggap diam
#define VITAL_WINDOW_SAMPLES    100     // 4 detik @ 25 sampel/detik (sesuai algoritma Maxim)

// ---------------------------------------------------------------- Tombol ---
#define SOS_HOLD_MS             3000    // tekan-tahan tombol SOS
