// =============================================================================
//  Smart Safety Helmet watch app — configuration
// =============================================================================
#pragma once
#include <stdint.h>

// ------------------------------------------------------------------ Pairing --
// The watch is NOT paired by default. The helmet it works with (its MAC and a random key made for
// this pair) is stored in flash by the serial command `pair <helmet MAC> <key>` (see the dashboard's
// USB setup page); `unpair` forgets it.
//
// Network-wide ESP-NOW key, exactly 16 characters, identical to firmware/helmet/config.h. It only
// protects the exchange of the per-pair key: change it before field use.
#define SSH_ESPNOW_PMK            "SSH-PMK-key-0001"

// ------------------------------------------------------------------ Timing ---
#define SSH_HEARTBEAT_MS          1000
#define SSH_VITALS_MS             2000
#define SSH_LINK_TIMEOUT_MS       5000     // no packet from the helmet -> link lost
#define SSH_SCAN_DWELL_MS         150      // per channel while searching for the helmet
#define SSH_SCAN_MAX_CHANNEL      13
#define SSH_SOS_RETRY_MS          500
#define SSH_FALL_CANCEL_WINDOW_MS 5000
#define SSH_WIFI_SHARE_RETRY_MS   500
#define SSH_WIFI_SHARE_WINDOW_MS  90000    // keep offering Wi-Fi to a helmet in setup mode this long
#define SSH_WIFI_REQUEST_EVERY_MS 30000    // watch without Wi-Fi asks the helmet this often

// When true the radio never enters modem sleep, so ESP-NOW packets are not missed.
// Costs battery; set to 0 to test the difference.
#define SSH_DISABLE_WIFI_POWER_SAVE 1

// ------------------------------------------------------------------ Vitals ---
#define SSH_MAX30102_ADDR         0x57
#define SSH_MAX30102_LED_CURRENT  0x3C     // LED drive (0x00-0xFF); raise if the skin signal is weak
#define SSH_SKIN_CONTACT_IR_MIN   30000    // mean IR below this = sensor not on the skin
#define SSH_STILL_DEVIATION_G     0.06f    // mean |a - mean| above this = hand moving
#define SSH_VITAL_WINDOW          100      // 4 s at 25 samples/s (Maxim algorithm)

// ------------------------------------------------------------------- UI -----
#define SSH_SOS_HOLD_MS           3000

// ------------------------------------------------------------ Screen sleep ---
// Only the screen sleeps (brightness 0); the chip keeps measuring and talking to the helmet.
#define SSH_SCREEN_SLEEP_ENABLED  1
#define SSH_SCREEN_OFF_MS         30000    // no touch for this long -> screen off
#define SSH_WRIST_WAKE_ENABLED    1        // turning the watch face-up wakes the screen
// Sign of the IMU Z axis when the watch lies face-up (+1 or -1). Check the boot log line
// "IMU at boot: x=.. y=.. z=.." with the watch lying face-up on a table.
#define SSH_FACE_UP_SIGN          -1       // board lying screen-up read z = -1.07 g (2026-11-16)
#define SSH_FACE_UP_G             0.75f    // face-up when sign*z is above this...
#define SSH_FACE_AWAY_G           0.35f    // ...after having been below this (arm hanging / turned)
#define SSH_WRIST_HOLD_MS         300      // face-up must last this long
#define SSH_WRIST_WINDOW_MS       1500     // and come within this time after "face away"

// Buttons: a short press toggles the screen (on <-> off), like a phone's power key.
// A very long PWR press is handled by the AXP2101 itself (powers the watch off).
#define SSH_BOOT_BUTTON_ENABLED   1        // BOOT button on GPIO0 (pressed = low)
#define SSH_PWR_BUTTON_ENABLED    1        // PWR button, read (only) via TCA9554 input pin 4
#define SSH_BOOT_GPIO             0
#define SSH_TCA9554_ADDR          0x20
#define SSH_PWR_EXIO_PIN          4
