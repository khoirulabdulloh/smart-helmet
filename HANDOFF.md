# Handoff — Smart Safety Helmet

**Purpose:** continue this project in a new Claude Code session, possibly on another PC.
Start the new session in this folder and say: *"Read HANDOFF.md and continue from 'Next steps'."*

Last updated: 2026-11-16 · Version: **0.4.0** (see [CHANGELOG.md](CHANGELOG.md))

---

## 1. Project in one paragraph

Smart safety helmet for workers. A **helmet** (Waveshare ESP32-C5) reads fall/impact (MPU6050), gas (MQ-2), temperature/humidity (DHT11) and GPS (ATGM336H), sounds a buzzer, and sends everything over Wi-Fi/MQTT to a **local Control Room server** (Node.js). A **wrist watch** (Waveshare ESP32-S3 Touch AMOLED 1.8, **V2** board) keeps its factory launcher and runs a **"Safety Helmet" app**: MAX30102 BPM/SpO2, helmet alarms, touch SOS, "I'm OK" after a fall. The watch talks **only to its helmet** over ESP-NOW. The server shows a **Control Room dashboard** and a **worker phone web app** with push notifications.

Full details: [docs/01-system-specification.md](docs/01-system-specification.md), [docs/02-wiring.md](docs/02-wiring.md), [docs/03-bill-of-materials.md](docs/03-bill-of-materials.md), [docs/04-helmet-wiring-diagram.svg](docs/04-helmet-wiring-diagram.svg).

## 2. Decisions already made (do not re-ask)

| Topic | Decision |
|---|---|
| Language | **Everything in English**: docs, firmware UI and serial text, code comments, dashboard, web app, notifications. (The user chats in Indonesian.) |
| Helmet ↔ watch | **ESP-NOW**, encrypted, paired by MAC. Helmet Wi-Fi locked to **2.4 GHz**. Bluetooth considered and rejected (2026-11-12) |
| Who talks to MQTT | **The helmet**, not the watch: critical alarms must not depend on the watch |
| Wi-Fi credentials | **Never in code.** Helmet stores them in flash (setup hotspot `SSH-H001-Setup`, or shared by the watch). **Two-way sharing:** whichever device has Wi-Fi gives it to the other, after the wearer confirms on the watch. Claude must not read or type Wi-Fi passwords itself |
| MAX30102 placement | Wrist |
| Server | **Local** PC in the Control Room, one Node.js process with a **built-in MQTT broker (Aedes)** |
| Phone app | **Web app (PWA)** over **HTTPS with a local CA** + **Web Push** |
| Helmet actuators | Buzzer (plus onboard RGB status LED) |
| Watch firmware | **Keep the factory firmware** (Waveshare ESP-Brookesia "Phone" launcher); Safety Helmet is **an app inside it**; since 2026-11-17 only **Clock, Settings and Safety Helmet** stay in the launcher (the sync script removes the other 9 factory apps, `-RemoveApps @()` keeps them), built with **ESP-IDF 5.5.5**. Do **not** flash the standalone Arduino watch sketch (`firmware/wrist/`) |
| Watch screen | Sleeps after 30 s (screen only); wakes on tap, BOOT/PWR short press (toggle), wrist raise, or any alarm/question |
| Flashing | **Ask the user before flashing a device**, unless they just asked for it |
| BPM / SpO2 accuracy | **Not required** (decided 2026-11-17): the MAX30102 readings stay as they are (noisy, unverified). Do not offer to tune `ssh_vitals.cpp`; the HR/SpO2 alarms must not be relied on |
| Hardware testing | **Resumed for wired parts** (2026-11-16): DHT11, GPS, buzzer, battery level all work. 2026-11-17: MPU6050 detected, MQ-2 wired and calibrated (gas response not verified) |

## 3. Hardware facts

| Item | Value |
|---|---|
| Watch board | **V2**: CO5300 display + CST820 touch (0x15) |
| Watch I2C | SDA = GPIO15, SCL = GPIO14 (the Arduino core's board file lists them reversed) |
| Watch chips | TCA9554 0x20, **QMI8658 0x6B (internal IMU)**, AXP2101 0x34, MAX30102 **0x57** |
| Watch IMU quirk | QMI8658 reports big-endian (CTRL1 = 0x60) but sends **little-endian** data. Face-up = **negative z** |
| Watch buttons | BOOT = GPIO0 (pressed = low). PWR = TCA9554 input pin 4 (idle level 0), read-only. A long PWR press powers the watch off (AXP2101 hardware) |
| Watch MAC | **90:70:69:FE:A4:58** (in `status`; not in the code any more: pairing is stored in flash) |
| Helmet chip | ESP32-C5 rev v1.0, **CH343 USB-UART bridge**: build with `CDCOnBoot=default` |
| Helmet MAC | **38:44:BE:AA:43:48** (in `status`) |
| Pairing | **Unpaired by default** (decided 2026-11-17). `pair <MAC> <32 hex key>` / `unpair` over serial, or the dashboard's USB setup page (wizard: read both MACs, random key per pair). The pair is kept in flash. The project helmet and watch are paired with each other (2026-11-17) |
| Serial ports (first PC) | Watch COM17, helmet COM18 (differ on other PCs) |
| Helmet sensors (2026-11-16) | **Wired and working:** DHT11 on **GPIO4** (25.8 °C / 64 %), GPS TX → GPIO24 (data OK, no fix indoors), GPS RX → GPIO23 (optional), **buzzer** (beeps; a broken wire was repaired 2026-11-17, IMPACT and FALL alarms verified audible), **battery level 4.10 V / 90 %** from the board's own divider. **Added 2026-11-17:** MPU6050 at 0x68: IMPACT (> 4 g) and the free-fall + impact stages of FALL verified with the new serial command **`mpu`** (30 s |a| monitor); FALL verified end to end with the still stage (drop it from ~50 cm and leave it untouched); MQ-2 AO → divider **10k over 15k** (ratio 25/15, 5 V → 3.0 V) → **GPIO1**. In clean air AO = 0.109 V (GPIO1 ~60 mV, near the ADC's low end), `cal` gave **R0 = 49.998**. Gas detection **verified** 2026-11-17 with an unlit butane lighter (918 mV, ratio 0.135, GAS_DANGER raised and cleared). DHT11 sometimes fails on the first read after boot. Serial command **`diag`** checks GPS data flow, a DHT read, raw ADC and the I2C bus |
| Helmet battery sense (from the schematic) | **Built into the board:** BAT → R10 200k → **GPIO6** → R16 100k → GND (ratio 3.0). Charger IC ETA6098 (no fuel gauge). 32 kHz crystal not fitted (GPIO0/1 free). On battery the board's "5V" pin carries the battery voltage (power-path MOSFET Q2). The external 100k/100k divider on GPIO5 from the first draft is **not needed** (the user's one read 0 V / negative: should be removed). Schematic: `files.waveshare.com/wiki/ESP32-C5-WIFI6-KIT-NXRX/ESP32-C5-WIFI6-KIT-NXRX-Schematic.pdf` |
| Site network | `meParaDx` (phone hotspot, 2.4 GHz WPA2-Personal; channel changes 1/11). When it disappears the helmet falls back to setup mode. `STAFF` cannot be used (5 GHz only, WPA2-Enterprise) |
| Addresses on meParaDx | Server PC 10.150.188.138, helmet 10.150.188.111, watch 10.150.188.99 (DHCP: may change) |
| First PC | Port 8080 is taken by another program, so the server's HTTP page uses 8090 |

## 4. Status

| Part | Folder | Status |
|---|---|---|
| Docs | `docs/` | ✅ English: spec, wiring, BOM, helmet wiring diagram (SVG) |
| Helmet firmware (Arduino, ESP32-C5) | `firmware/helmet/` | ✅ Flashed and running. Wi-Fi manager (flash storage, setup hotspot, Wi-Fi from/to the watch), MQTT online on the dashboard. Sensors DHT11, GPS, battery and MPU6050 detection verified; MQ-2 calibrated and gas response verified; IMPACT and FALL verified. Latest build flashed on COM12 (2026-11-17) |
| Watch app (ESP-IDF, inside factory launcher) | `firmware/wrist-app/` | ✅ Flashed and running. Tested: install next to factory apps, helmet link, helmet → watch Wi-Fi sharing, screen sleep with tap/BOOT wake (2026-11-17), IMU ~1 g, IMPACT alarm card (alerts are ACKed by the watch and repeated by the helmet until ACK, so they show up immediately; OK on the card sends `PKT_ALARM_ACK` so the helmet silences/closes that alarm; helmet warning beep = two beeps like the watch) + alarm wake + **beep on the watch speaker** (new `ssh_sound.cpp`; no vibration motor on the board). FALL flow incl. I'M OK and a real-time countdown (watch counts locally). SOS from the watch and **cancel SOS** (hold 3 s, new `PKT_SOS_CANCEL`), both user-reported OK. **BPM/SpO2 on the wrist:** values appear and reach the helmet, but they are noisy and unverified (BPM jumped 100-187 at rest, SpO2 often pegged at 100; no reference value) - compare with a reference and tune `ssh_vitals.cpp` before trusting the heat/HR/SpO2 alarms. HEAT_STRESS alarm verified end to end (active, card, OK, auto-clear). Wrist-raise wake and PWR button (user-reported OK). Serial console on the watch and helmet (`status` JSON, `wifiset`), dashboard Stop sound and USB setup page (page not yet used with a real USB device). **Untested:** other alarm cards, wrist-raise, PWR button. Flash with `sync-wrist-app.ps1 -Flash` from a normal PowerShell window: it resets the watch a second time (the screen otherwise stays stuck after a flash and the watch has no reset button). The script does not work when started through bash/cmd (export.ps1 does not set PATH there) |
| Server + dashboard + worker web app | `server/` | ✅ Working with the real helmet. 20/20 E2E tests pass after the English translation (re-run 2026-11-17) |
| Helmet simulator / E2E test | `server/tools/` | ✅ English; the E2E test checks the simulator output text `acknowledge received`, so keep them in sync |
| Server README | `server/README.md` | ✅ Written (2026-11-17) |
| Standalone Arduino watch sketch | `firmware/wrist/` | ⛔ Superseded, do not flash. Can be deleted |
| Known log noise | watch | `wifi: Haven't to connect to a suitable AP now!` about once per second while the watch has no Wi-Fi. Harmless |
| Unexplained | watch | The display went dark once before screen sleep existed (watch kept running). Not seen since |

## 5. Next steps (in order)

1. **Optional cleanup:**
   - Optional: delete `firmware/wrist/`; rate-limit the watch's ESP-NOW sends while it has no Wi-Fi to quiet the log.
2. **Hardware tests are done** (2026-11-17): helmet sensors, IMPACT, FALL, gas, heat, buzzer, SOS and cancel, alarm cards, watch wake (tap, BOOT, PWR, wrist raise), ACKed alerts. Left out on purpose: BPM/SpO2 accuracy and the HR/SpO2 alarm cards.
3. For real use: a dedicated 2.4 GHz router with a **fixed server IP**, change all default passwords and the ESP-NOW keys (PMK/LMK in both firmwares).
4. Optional: push this repository to GitHub so another PC can `git clone` it instead of relying on OneDrive.

## 6. Setting up another PC

### 6.1 Arduino (helmet firmware)
- Arduino IDE 2.x (includes `arduino-cli`), ESP32 core **3.3.x** (tested 3.3.12).
- Libraries: PubSubClient 2.8, ArduinoJson 7.4.3, DHT sensor library 1.4.7 (+ Adafruit Unified Sensor), TinyGPSPlus 1.0.3.
- Board settings: [firmware/helmet/README.md](firmware/helmet/README.md).
- Compile + upload: `arduino-cli compile -b "esp32:esp32:esp32c5:FlashSize=16M,PSRAM=enabled,CDCOnBoot=default,PartitionScheme=app3M_fat9M_16MB" -u -p COMxx firmware/helmet`

### 6.2 Server
- Node.js **≥ 22.5** (tested 24.18):
```bash
cd server
npm install
npm start
```
- First run creates `config.json` (from `config.example.json`) and `data/` (SQLite DB, local CA, VAPID keys). Both are git-ignored. Change the passwords in `config.json`.

### 6.3 ESP-IDF 5.5.5 (watch app)
ESP-IDF does **not** support spaces in paths, so the toolchain and builds live in `C:\Espressif`:
```bash
git clone -b v5.5.5 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git C:/Espressif/esp-idf-v5.5.5
```
```powershell
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"; & C:\Espressif\esp-idf-v5.5.5\install.ps1 esp32s3
```
Waveshare's factory firmware source (sparse clone):
```bash
git clone --depth 1 --filter=blob:none --sparse https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8.git C:/Espressif/work/amoled18
```
```bash
git -C C:/Espressif/work/amoled18 sparse-checkout set firmware/brookesia
```
Copy the app in, patch, and build (from the project folder):
```powershell
.\firmware\wrist-app\tools\sync-wrist-app.ps1 -Build
```
Flash only the app partition (fast; keeps everything else):
```powershell
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"; . C:\Espressif\esp-idf-v5.5.5\export.ps1; idf.py -C C:\Espressif\work\amoled18\firmware\brookesia\v2 -B C:\Espressif\work\build-v2 -p COMxx app-flash
```
Use `flash` instead of `app-flash` for a full flash (needed on a watch that still has pure factory firmware).

### 6.4 Restoring the watch to factory firmware
Official image `firmware/ESP32-S3-Touch-AMOLED-1.8-V2-FactoryOnly-260915.bin` in the Waveshare repo (16 MB, full flash at 0x0):
```powershell
esptool --chip esp32s3 --port COMxx --baud 921600 write-flash 0x0 ESP32-S3-Touch-AMOLED-1.8-V2-FactoryOnly-260915.bin
```
(esptool is also bundled with the Arduino ESP32 core under `%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\`.)

## 7. Gotchas learned

- **Never upload `firmware/wrist` to the watch**: it erases the factory launcher (happened once on 2026-11-11, restored).
- `WiFi.macAddress()` returns zeros before Wi-Fi starts; both firmwares read the MAC with `esp_read_mac(..., ESP_MAC_WIFI_STA)`.
- Waveshare's `system_status` owns the watch Wi-Fi: switch it on with `set_wifi_enabled(true)` (its monitor stops a radio started any other way); join networks with `connect_wifi()`.
- Brookesia's gesture layer sits on the top layer and can catch touches meant for your own top-layer objects. Use LVGL's inactivity timer to detect "any touch".
- GCC 14 (ESP-IDF 5.5) reports `-Werror=array-bounds` false positives for `std::sort` on tiny arrays.
- Waveshare's `main.cpp` uses LF line endings; the sync script patches it with regexes.
- `web-push` has no default ESM export: `import * as webpush from 'web-push'`.
- The built-in browser rejects the self-signed HTTPS; set `localPreviewPort` (8091) and open `http://localhost:8091`.
- Serial logs are not buffered: start recording **before** asking the user to test something on the watch.
- Server test logins (example config): Control Room `ganti-password-control-room`; worker `H001` / PIN `1234`. Change for real use.
