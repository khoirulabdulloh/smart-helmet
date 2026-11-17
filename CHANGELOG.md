# Changelog

All notable changes to this project. Dates are YYYY-MM-DD.

## [Unreleased]

### Fixed
- **Stale alarm on the dashboard** (for example "Watch disconnected" after the helmet restarted): a helmet that restarts forgets its alarms without sending "cleared", so the server kept them until someone pressed Acknowledge. The server now drops an active alarm older than 15 s when the helmet's telemetry reports `active_alarms: 0`. The helmet side was checked: after a watch reset the alarm is raised and cleared again within a second once the watch is back.
- **Watch screen frozen after a reset from USB** (opening the serial port, a flash): the panel and touch reset pins are not wired to the ESP32 (the BSP uses `GPIO_NUM_NC`), so they kept their old state. `ssh_panel.cpp` now pulses the reset lines on the TCA9554 expander (pins 0..2) first thing in `app_main`. Verified: one USB reset and the screen is normal. The second reset in `sync-wrist-app.ps1 -Flash` is kept but no longer needed.
- USB setup pairing wizard: waits for the device to boot (a watch reports address 00:00:00:00:00:00 and `paired:false` for the first seconds and lost commands), asks for `status` until it answers, sends `pair` up to 4 times and checks `paired:true`. Verified with real devices.

### Added
- Helmet serial command **`mpu`**: 30 s monitor of the total acceleration (min/max per 250 ms, silent at rest) and the fall-detector phase, to see how close a movement comes to the thresholds.
- Helmet serial commands **`hold`** / **`release`**: keep GPIO10 HIGH (max 10 min) to measure the buzzer circuit. Opening the serial port resets the helmet, so the monitor script keeps the port open.
- Helmet serial command **`diag`**: GPS data flow (characters, valid sentences, fix), one forced DHT11 read, raw ADC on the battery and MQ-2 pins, I2C bus scan. Runs inside the sensor task.
- Simulator, end-to-end test and `package.json` description translated to English; E2E re-run: 20/20 passed.
- `server/README.md`: install, config, ports, MQTT topics, phone certificate setup, tools, security notes.

- **Watch alarm sound** (`ssh_sound.cpp`): the overlay plays beeps on the watch speaker (ES8311). FALL/CRITICAL: three fast high beeps repeating; HIGH (e.g. IMPACT): two beeps repeating; MEDIUM/LOW: one beep. Stops when the card is closed, 15 s safety limit. The board has no vibration motor.

- **Watch serial console** (`ssh_console.cpp`, USB): `help`, `info`, `status` (JSON), `wifi`, `wifiset`, `wififorget`, `sos`, `soscancel`, `ack <code>`, `wake`, `reboot`. Verified on the watch: `help`, `info`, `status`, `wifi`, `sos`, and the SOS state after a dashboard acknowledge.
- USB setup page: **Choose a network** list (scan by the device with the new serial command **`wifiscan`** on the helmet and the watch, the Wi-Fi this PC is connected to, and the networks saved on this PC) and `GET /api/pc-wifi` (names only; the password is never read from Windows). Verified: `wifiscan` on both devices (helmet 5 networks, watch 7) and the endpoint. The page itself was not used with a real USB device yet.
- Helmet serial commands **`status`** (JSON), **`buzzstop`** and **`wifiset {json}`**; MQTT command **`buzz_stop`**.
- Dashboard: **Stop** / **Stop sound** buttons next to Sound, and a **USB setup** page (`/usb.html`, Web Serial) to set Wi-Fi and server on a helmet or a watch and to use their serial console. `GET /api/server-info` offers this PC's addresses.
- Helmet serial command **`server <ip>[:port]`**: saves the Control Room server address in flash (used at the next MQTT connect), so a changed PC address no longer needs the setup hotspot.
- `server/start-dashboard.bat`: one double-click to start the Control Room server and open the dashboard.
- **Cancel SOS from the watch**: after an SOS is sent the button becomes "CANCEL SOS (hold 3 s)". New packet `PKT_SOS_CANCEL` (0x07, header only, repeated every 300 ms for up to 5 s until the helmet ACKs). The helmet clears the SOS alarm (buzzer stops, Control Room gets the cleared event). If the helmet does not answer, the SOS stays active.
- `sync-wrist-app.ps1 -Flash [-Port COM13]`: build, flash the app partition, then reset the watch a second time via RTS and wait for "firmware is ready". The watch has no reset button and its screen stays stuck after a flash until it is reset again. Run it from a normal PowerShell window.

- **Reliable alerts helmet -> watch**: the watch ACKs every `PKT_ALERT` and the helmet repeats it (same seq, every 400 ms, up to ~20 s, one slot per alarm code) until the ACK arrives; the watch drops repeats of an alert it already handled. Before, one lost ESP-NOW frame meant the card did not appear until another event.

- **OK on a watch alarm card now reaches the helmet**: new `PKT_ALARM_ACK` (0x08, carries the alarm code, repeated every 300 ms for up to 5 s until the helmet ACKs). The helmet closes a latched alarm (FALL, IMPACT) or silences the others, for that alarm only; before, OK only closed the card and the helmet buzzer kept sounding.
- **Helmet buzzer patterns start at the moment the alarm starts** (they were locked to a global clock, which delayed the first beep). The warning pattern (HIGH, e.g. IMPACT) is now two beeps, 200 ms on / 150 ms off, then a 0.9 s pause, like the watch (was three beeps every 5 s). Critical stays fast and continuous; the FALL countdown stays one short beep per second.

### Changed
- **Pairing is no longer in the code**: `WRIST_MAC`, `SSH_HELMET_MAC` and the shared LMK were removed. Helmet and watch are **unpaired by default** (they ignore every packet and stay quiet) and are paired with the serial command `pair <MAC> <32 hex key>` (`unpair` forgets it), or with the new **Pair a watch with a helmet** wizard on the dashboard's USB setup page (reads both MACs, makes a random key per pair, hides the key in the console). The pair is stored in flash (helmet: Preferences `pair`; watch: NVS `ssh_pair`). `status` shows the device's own MAC, `paired` and the peer MAC; the watch app shows "Helmet not paired". Only the network-wide PMK remains in the code. Verified on hardware: both unpaired after the flash (`paired:false`, no link), then paired with a random key over serial: both `paired:true`, link up, helmet still on MQTT; the pair survived a reset of both devices. The wizard page itself was not clicked through with real USB devices.
- **Serial output is quiet by default**: the helmet's background log lines (new `serial_log.h`) and the watch's ESP-IDF log (level NONE once the console starts) are off; `log on` / `log off` toggle them (`log` shows the state, `status` JSON has `log`). Answers to commands always print. `sync-wrist-app.ps1 -Flash` now checks the watch with the console `status` command instead of waiting for a log line. Verified: watch 0 lines quiet, 16 lines with `log on`, 0 after `log off`; helmet prints `[ALARM]` events only with `log on`.
- USB setup page fills the server IP from the PC's Wi-Fi address when the chosen network is the one the PC is on, and warns when the PC is on another network (the helmet then cannot reach the server).
- All logins set to `admin` (2026-11-17, user's choice): Control Room password, MQTT admin, both helmets' MQTT passwords and worker PINs in the local `server/config.json` (git-ignored), and `MQTT_PASSWORD` in `firmware/helmet/config.h` (helmet reflashed). `server/config.example.json` keeps its placeholders. The ESP-NOW keys are unchanged (they must be exactly 16 characters).
- Helmet pins changed to match the built helmet: **DHT11 → GPIO4**, **GPS RX (ESP TX1) → GPIO23** (was swapped).
- **Battery level now uses the board's own divider** (BAT → 200k → GPIO6 → 100k, ratio 3.0), found in Waveshare's schematic. The external 100k/100k divider on GPIO5 is no longer needed.
- **MQ-2 AO moved to GPIO1** (GPIO6 belongs to the battery divider; the 32 kHz crystal is not fitted, so GPIO1 is free). MPU6050 INT not used.
- Wiring doc (§1.8, §1.9 rewritten from the schematic), bill of materials and wiring diagram (v0.4) updated.
- **MQ-2 divider: 10 kΩ over 15 kΩ** (the 3.3 kΩ is removed; briefly 10 kΩ over 15 kΩ + 3.3 kΩ): `MQ2_DIVIDER_RATIO` = 25 / 15, 5 V → 3.0 V at GPIO1. Wiring doc §1.3, BOM and diagram updated.
- Wiring diagram v0.5: the ESP32 headers follow Waveshare's official pinout (pin 16 on both sides is VBAT, ADC channels shown, USB-C "USB"/"UART" and BAT at the bottom edge).

### Tested on hardware (2026-11-17, watch)
- Screen wake by touch and by BOOT button OK on the slimmed launcher; IMPACT alarm card appears on the watch (helmet on the meParaDx hotspot, wakes the screen) and the watch beeps. Right after flashing, touch wake did nothing twice until the watch was reset via RTS.
- FALL flow OK on the watch: card with countdown, 3-beep alarm, I'M OK cancels, expiry raises the active alarm. Helmet `mpu` log of two drops (USB cable attached): free fall down to 0.02-0.06 g for 0.15-0.3 s, impact 4-14 g, still 0.96 g for 2 s -> FALL. A missed drop was only a hand movement (free fall ~10 ms, below the 100 ms minimum). Thresholds unchanged.

### Tested on hardware (2026-11-17, helmet buzzer)
- The buzzer had been silent because of a **broken wire in the buzzer path**; after the repair the circuit is OK: the buzzer also sounds for real IMPACT and FALL alarms; `hold` keeps it sounding; `buzz` (3 s of 250 ms beeps) and the power-on beep were heard.

- SOS from the watch tested by the user (2026-11-17), reported working, and the new cancel-SOS button also reported working. No details logged.
- `sync-wrist-app.ps1 -Flash` ran end to end: build OK, hash verified, second reset, "WATCH READY".

### Tested on hardware (2026-11-17, gas and alert delivery)
- MQ-2 gas response verified with an unlit butane lighter: AO rose from ~206 mV to 918 mV (ratio 0.135), `GAS_DANGER` raised and cleared as the gas dispersed; baseline returned to normal afterwards (no recalibration needed, R0 49.998).
- After the alert retry change, IMPACT alarms appear on the watch immediately (user-reported).
- OK on the watch card silences/closes the alarm on the helmet; the helmet buzzer now starts immediately with the two-beep pattern (user-reported).

- BPM/SpO2 on the wrist (2026-11-17): the MAX30102 contact is detected and values reach the helmet (flag 0x07 for ~33 s). **Accuracy is not verified and the readings are noisy**: BPM jumped 100 / 107 / 125 / 166 / 187 at rest and SpO2 sat at 100 in 8 of 14 samples. No reference value was recorded, so it is unknown whether the sensor fit or the algorithm is at fault. Left as is.

- HEAT_STRESS verified (2026-11-17, hair dryer on the DHT11, peak 47.6 C): active after the heat index stayed >= 41 C for 60 s (value 46.8 C), the card appeared on the watch and OK silenced it on the helmet, and the alarm cleared by itself when the heat index fell to about 40 C (hysteresis 1 C).

- Wrist-raise screen wake and the PWR button tested by the user (2026-11-17): both work (user-reported, no log captured).

- Control Room (2026-11-17): with the helmet pointed at the PC (`server 10.150.188.142`), Helm 01 shows online with live data; the Sound button makes the helmet buzz; IMPACT and SOS alarms appear in the alarm history (IMPACT auto-clears after 30 s, SOS cleared by Cancel SOS on the watch). Acknowledge from the dashboard verified: SOS (started from the watch console) stayed active until Acknowledge, then the history shows "Acknowledged (Control Room)" and the watch went back to idle. The earlier SOS that closed itself after 4-6 s was most likely a touch on the cancel button. Not yet tested live: `wifiset` saving a real Wi-Fi, and the USB setup page with a real USB device.

### Fixed (watch)
- FALL countdown on the watch jumped (20 -> 15, stuck at 13, then 9): it only followed ESP-NOW packets, which can be lost. The watch now counts down on its own clock and re-syncs to the helmet only when a new packet differs by 2 s or more.

### Fixed
- Battery always read 0 V and raised a false `BATTERY_CRITICAL` alarm. What looked like the MQ-2 reading on GPIO6 (1364 mV) was really the battery (× 3 = 4.09 V).

### Tested on hardware (2026-11-16)
- DHT11 OK (25.8 °C, 64 %), GPS module OK (valid NMEA; no fix indoors), buzzer OK, battery 4.10 V (90 %), no active alarms.

### Tested on hardware (2026-11-17)
- Firmware flashed to the helmet on COM12 (new `MQ2_DIVIDER_RATIO` 25/15).
- MPU6050 detected (I2C 0x68, `[MPU] OK`). `mpu` test: at rest |a| = 0.95–0.97 g; hard knocks raised **IMPACT** correctly (4.9, 6.6, 8.6 g, peaks up to 11 g). Second run with real drops: free fall (300–400 ms) and impact (2.6–12 g) detected every time, but **FALL never fired**: the helmet was picked up again before the 2 s "still" check. The final "still" stage is untested (drop the helmet and leave it untouched for ~20 s).
- MQ-2 AO measured 0.109 V in clean air; GPIO1 reads ~60 mV, matching the 10k/15k divider. `cal` stored **R0 = 49.998** (the old 1.312 came from a floating pin).
- A smoke test gave no clear response (GPIO1 stayed 59–70 mV); gas response was **not verified** and the test was closed by the user's decision.
- DHT11 OK (31.3 °C, 53 %); it can fail on the first read after boot and now and then in `diag` (3 of 16 reads).

### Changed (watch, 2026-11-17)
- Launcher slimmed down: `sync-wrist-app.ps1` removes Calculator, Draw, Gravitysphere, SpecAnalyzer, Music, Gallery, Video, Recorder and Xiaozhi (kept: Clock, Settings, Safety Helmet). Boot is faster (ready after 1.8 s instead of 4.1 s). Built with ESP-IDF 5.5.5 installed in `C:spressif` on this laptop and flashed to COM13 (app partition only). Reason: the screen would not wake reliably; whether the apps were the cause is unproven.

### Planned
- Test the watch app with the helmet sensors wired: vitals on the wrist, SOS, fall flow ("I'M OK"), alarm cards, wrist-raise and alarm wake.
- Retire the standalone Arduino watch firmware (`firmware/wrist/`).
- Optional: delete `firmware/wrist/`; rate-limit the watch's ESP-NOW sends while it has no Wi-Fi.

## [0.4.0] — 2026-11-16

### Added
- **Watch app `firmware/wrist-app/`**: "Safety Helmet" app built into Waveshare's factory ESP-Brookesia firmware (ESP-IDF 5.5.5, V2 board); every factory app is kept.
  - Background service: MAX30102 driver + Maxim SpO2/HR algorithm, QMI8658 "hand still" check, encrypted ESP-NOW link with the helmet (heartbeat, vitals, SOS, "I'm OK"), channel scan when the watch has no Wi-Fi.
  - System-wide overlay on LVGL's top layer: fall confirmation with countdown and **I'M OK**, alarm cards with advice, Wi-Fi questions, confirmations.
  - Launcher app screen: BPM/SpO2, measurement hint, **SOS (hold 3 s)**, helmet status, link and Wi-Fi info, "Send Wi-Fi to helmet".
  - Generated launcher icon (`tools/make_icon.py`) and `tools/sync-wrist-app.ps1` (copy into the Waveshare tree, patch `main.cpp`/CMake, build).
- **Two-way Wi-Fi sharing**: new `PKT_WIFI_REQUEST`. A helmet with saved Wi-Fi answers a watch without Wi-Fi; the watch asks the wearer and joins through Waveshare's `system_status::connect_wifi()`, so Settings keeps the network. Watch → helmet sharing works the other way round for a helmet in setup mode.
- **Watch screen sleep** (`ssh_screen.cpp`): screen off after 30 s without a touch (only the screen; measuring and the helmet link continue). Wakes on tap (first tap swallowed), BOOT or PWR short press (toggle on/off), wrist raise, or any alarm/question. The brightness chosen in Settings is restored (linker `--wrap` of `bsp_display_brightness_set`).
- **BOOT and PWR buttons**: BOOT on GPIO0; PWR read-only from the TCA9554 expander (input pin 4).
- Log lines for the Wi-Fi questions and answers (`SSH:service`).

### Fixed
- Watch IMU read ~4.3 g at rest: the QMI8658 reports big-endian (CTRL1 = 0x60) but sends little-endian data. Now ~1.07 g; this also fixes the "hand still" check for BPM/SpO2. Face-up is negative z on this board.
- Tap did not wake the screen: Brookesia's gesture layer received the touch. Wake now uses LVGL's inactivity timer, so a touch anywhere wakes the screen.
- Watch asked the helmet for Wi-Fi while it was still connecting to its saved network at boot. It now asks only when no network is saved or the saved one has failed for 60 s; an open question closes itself once the watch is on Wi-Fi.
- Watch vitals: GCC `-Werror=array-bounds` false positive in the median (replaced `std::sort` with a bounded insertion sort).
- Dashboard layout on phone-width screens (alarm buttons cut off, sideways scrolling).

### Tested on hardware
- 2026-11-13: watch flashed (factory firmware + Safety Helmet), helmet firmware updated. The watch finds the helmet within ~0.5 s; watch → helmet → server → dashboard works (server cleared `WRIST_DISCONNECTED`).
- 2026-11-13: helmet → watch Wi-Fi sharing end to end: one tap on **Connect**, network saved, reconnects after a restart.
- 2026-11-16: screen off after 30 s; tap, BOOT and PWR wake/toggle confirmed.
- Helmet Wi-Fi setup hotspot used to put the helmet on `meParaDx`; helmet online on the dashboard.

### Notes
- When the `meParaDx` hotspot disappeared, the helmet correctly fell back to setup mode. The `STAFF` network cannot be used by the helmet (5 GHz only, WPA2-Enterprise).

## [0.3.0] — 2026-11-12

### Added
- Helmet **Wi-Fi manager** (`firmware/helmet/wifi_manager.*`): Wi-Fi name, password and MQTT server stored in flash; **setup mode** with hotspot `SSH-<ID>-Setup` and a captive web page (network scan, password, server IP/port); automatic setup mode when the saved Wi-Fi fails for 2 min, with a retry every 5 min.
- **Wi-Fi provisioning from the watch**: new ESP-NOW packet `WIFI_CONFIG` and `STATUS_FLAG_SETUP`; the helmet sweeps channels to be heard by the watch and holds the channel while the watch answers. Helmet side done; watch side planned in the Brookesia app.
- Serial commands `wifi`, `setup`, `wifireset`; slow purple LED blink in setup mode.
- Helmet wiring diagram `docs/04-helmet-wiring-diagram.svg` (both headers with every pin, all modules, dividers, buzzer driver, power path, notes).

### Changed
- Wi-Fi credentials removed from `config.h`; MQTT server/port now come from flash (default from `config.h`).
- Helmet build uses **USB CDC On Boot = Disabled** (the Waveshare ESP32-C5 board has a CH343 USB-UART bridge).
- Watch reflashed with the official factory image again (user request); helmet firmware uploaded to the real board (MAC 38:44:BE:AA:43:48).

### Decided
- The helmet stays the MQTT gateway and the helmet ↔ watch link stays ESP-NOW (watch-as-gateway and Bluetooth evaluated and rejected; see spec §5.2).

## [0.2.0] — 2026-11-11

### Changed
- **Everything switched to English**: docs (renamed to `01-system-specification.md`, `02-wiring.md`, `03-bill-of-materials.md`), helmet firmware comments and serial messages, server logs and API errors, Control Room dashboard, worker web app, certificate page and push notifications.
- Watch strategy: the factory firmware must be kept; Smart Safety Helmet becomes an app inside it.
- Server HTTP certificate page moved from port 8080 to **8090** (8080 was taken on the first PC); web servers now bind IPv4 explicitly and exit with a clear message if a port is busy.
- `protocol.h` rewritten as plain C so the ESP-IDF watch app can share it.
- `WRIST_MAC` in the helmet config set to the real watch (`90:70:69:FE:A4:58`).

### Added
- Local Control Room server (`server/`): built-in MQTT broker with per-helmet login and topic ACL, HTTPS with a self-generated local CA, WebSocket live updates, SQLite logs, Web Push, Control Room dashboard (alarms, acknowledge, locate buzzer, map, history), worker PWA, certificate install page, localhost preview port, helmet simulator, end-to-end test (20/20 passing before translation).
- `HANDOFF.md` for continuing on another PC.

### Fixed
- Both firmwares printed MAC `00:00:00:00:00:00`; they now read it from eFuse.
- Server crashed on start because of the `web-push` ESM import.
- Wiring doc: watch I2C pins corrected to SDA = GPIO15, SCL = GPIO14.

### Incident
- The watch's factory firmware was overwritten by the standalone Arduino watch firmware during testing. It was **restored** the same day by flashing Waveshare's official `ESP32-S3-Touch-AMOLED-1.8-V2-FactoryOnly-260915.bin`.

## [0.1.0] — 2026-11-10

### Added
- System specification, wiring and bill of materials (Indonesian).
- Helmet firmware for Waveshare ESP32-C5 (Arduino): MPU6050 fall/impact detection, MQ-2 with auto R0 calibration, DHT11 heat index, ATGM336H GPS, battery sense, alarm engine with hysteresis/latching/acknowledge, buzzer patterns, encrypted ESP-NOW, MQTT with an offline alarm queue, status LED, serial commands.
- Standalone Arduino watch firmware (ESP32-S3 AMOLED): MAX30102 vitals with IMU stillness check, ESP-NOW channel scan, SOS and "I'm OK" screens. *(Superseded in 0.2.0.)*
