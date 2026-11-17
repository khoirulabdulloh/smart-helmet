# System Specification — Smart Safety Helmet

Document version: 0.2 (draft) · Date: 2026-11-11

## 1. Purpose

A smart safety helmet that monitors the worker's environment and body condition and sends hazard alarms in real time to:

1. the **worker's phone** (web app), and
2. the **Main Control Room** (supervisor web dashboard).

## 2. Architecture

```
┌──────────────────────────────────┐   ESP-NOW (2.4 GHz)    ┌───────────────────────────────────┐
│  WRIST DEVICE                     │ ◄────────────────────► │  HELMET (GATEWAY)                  │
│  Waveshare ESP32-S3               │  vitals, SOS,          │  Waveshare ESP32-C5-WIFI6-KIT      │
│  Touch AMOLED 1.8" (V2)           │  heartbeat  ►          │  N16R8                             │
│  Factory Brookesia launcher       │  ◄ helmet alarms, ACK  │  + MPU6050 (fall / impact)         │
│  + "Safety Helmet" app            │                        │  + MQ-2 (gas / smoke)              │
│  + MAX30102 (BPM, SpO2)           │                        │  + DHT11 (temperature / humidity)  │
│  + SOS button (touch screen)      │                        │  + ATGM336H (GPS + BDS)            │
└──────────────────────────────────┘                         │  + Buzzer                          │
                                                             └───────────────┬───────────────────┘
                                                                             │ Wi-Fi 2.4 GHz, MQTT
                                                                             ▼
                                                  ┌─────────────────────────────────────────────┐
                                                  │  LOCAL SERVER (PC in the Control Room)       │
                                                  │  • Built-in MQTT broker (Node.js / Aedes)     │
                                                  │  • HTTPS web server + WebSocket + Web Push    │
                                                  │  • SQLite log of telemetry and alarms         │
                                                  └──────────────┬──────────────┬───────────────┘
                                                                 ▼              ▼
                                                     Control Room dashboard   Worker web app (phone)
```

**Main rule:** only the **helmet** talks to the server. The wrist device talks only to its own paired helmet over ESP-NOW.

## 3. Helmet (ESP32-C5)

### 3.1 Hardware

| Component | Function | Interface |
|---|---|---|
| Waveshare ESP32-C5-WIFI6-KIT-N16R8 | Main controller + Wi-Fi gateway | — |
| GY-521 (MPU6050) | Fall and impact detection | I2C (0x68) |
| MQ-2 | Flammable gas and smoke | ADC (through a voltage divider) |
| DHT11 | Ambient temperature and humidity | 1-wire digital |
| ATGM336H | GPS + BeiDou location | UART1, 9600 baud, NMEA |
| Active buzzer | Local alarm on the helmet | GPIO through a transistor |
| Onboard RGB LED (GPIO27) | Status indicator | onboard |
| LiPo 3.7 V 3000 mAh | Power | onboard MX1.25 connector |
| 5 V step-up | Supplies the MQ-2 heater and the buzzer | — |

Pin details: see [02-wiring.md](02-wiring.md).

### 3.2 Functions

- Reads all helmet sensors periodically.
- Receives vitals (BPM, SpO2) and SOS from the wrist device over ESP-NOW.
- Evaluates hazards and raises alarms (buzzer + server + wrist screen).
- Sends routine telemetry and alarms to the local server over MQTT.
- Reports online/offline status (MQTT Last Will).

### 3.3 Read intervals

| Data | Interval |
|---|---|
| MPU6050 | 100 Hz (continuous, for fall detection) |
| MQ-2 | 1 s (moving average) |
| DHT11 | 2 s |
| GPS | 1 Hz (from the module) |
| Battery voltage | 10 s |
| Telemetry to server | 5 s |
| Alarms to server | **immediately** when they happen |

## 4. Wrist Device (ESP32-S3 AMOLED, factory firmware + app)

The watch keeps its **factory ESP-Brookesia launcher** and all its apps (Clock, Music, Settings, …). Smart Safety Helmet is added as a **new app** plus a small background service.

### 4.1 Hardware

| Component | Function | Interface |
|---|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.8 (V2: CO5300 + CST820) | Display, touch UI, vitals sender | — |
| MAX30102 | BPM and SpO2 | I2C (0x57) on the board bus |
| Onboard IMU (QMI8658) | Detects hand movement to validate readings | I2C onboard |
| Onboard PMU (AXP2101) | Battery percentage | I2C onboard |
| LiPo battery | Power | onboard connector |

### 4.2 Functions

- **Background service** (runs even when another app is open): measures BPM/SpO2, keeps the ESP-NOW link with the helmet, sends heartbeat and vitals.
- **Safety Helmet app**: shows BPM, SpO2, measurement quality, helmet status (temperature, gas, battery, GPS, server) and the **SOS button** (press and hold 3 s; resent until the helmet acknowledges). After the SOS is sent the same button becomes **Cancel SOS** (hold 3 s) for a false alarm.
- **System-wide alarm overlay**: helmet alarms appear on top of whatever app is open.
- **Fall confirmation**: when the helmet detects a fall, a full-screen overlay asks **"Are you OK?"** with a 15 s countdown and a large **I'M OK** button. If not pressed, the alarm goes to the Control Room.
- BPM/SpO2 are measured **only while the hand is reasonably still** (from the IMU).

### 4.3 Wi-Fi requirement

The factory firmware's Settings app owns the watch's Wi-Fi connection. ESP-NOW uses the same radio channel, so **the watch must join the same 2.4 GHz Wi-Fi network as the helmet**. When the watch is not connected to any Wi-Fi, the service scans channels 1–13 to find the helmet.

## 5. ESP-NOW Link (Helmet ↔ Wrist)

- **Band:** 2.4 GHz (ESP32-S3 has no 5 GHz). ESP-NOW uses the **same channel** as the Wi-Fi router the helmet is connected to.
- **Pairing:** by MAC address, written in the configuration of both firmwares. Packets from any other MAC are ignored.
- **Encryption:** ESP-NOW encrypted peers. A network-wide 16-character PMK in both firmwares, plus a random per-pair key (LMK) that is never in the code.
- **Pairing:** a helmet and a watch are unpaired by default and ignore each other. They are paired once over USB (serial `pair <MAC> <key>`, or the wizard on the dashboard's USB setup page) and the pair is kept in flash.
- **Heartbeat:** every 1 s. The link counts as lost after **5 s** without packets → the helmet reports `WRIST_DISCONNECTED`.
- **Power:** Wi-Fi modem sleep is disabled on the helmet so ESP-NOW packets are not missed (costs some battery).

### 5.1 Packet types

| Direction | Packet | Content |
|---|---|---|
| Wrist → Helmet | `HEARTBEAT` | seq, battery % |
| Wrist → Helmet | `VITALS` | seq, bpm, spo2, flags (valid / still / skin contact), battery % |
| Wrist → Helmet | `SOS` | seq (repeated every 500 ms until ACK) |
| Wrist → Helmet | `SOS_CANCEL` | seq (repeated every 300 ms for up to 5 s until ACK) |
| Wrist → Helmet | `FALL_CANCEL` | worker pressed "I'm OK" |
| Wrist → Helmet | `WIFI_CONFIG` | Wi-Fi SSID, password, MQTT server and port for a helmet in setup mode (see §5.2) |
| Helmet → Wrist | `ALERT` | alarm code, severity, state, countdown, trigger value |
| Helmet → Wrist | `STATUS` | temperature, humidity, gas level, GPS fix, helmet battery, server status |
| Helmet → Wrist | `ACK` | acknowledged seq and type |

The exact byte layout is in `firmware/helmet/protocol.h`, which must be identical in both firmwares.

### 5.2 Helmet Wi-Fi setup

The helmet's Wi-Fi name, password and server address are kept **in its flash, never in the source code**. When the helmet has no saved Wi-Fi, or the saved Wi-Fi is unreachable for 2 minutes, it enters **setup mode**:

1. **Setup hotspot** `SSH-<HELMET_ID>-Setup` (WPA2) with a captive web page at `http://192.168.4.1`, for setup from any phone or PC.
2. **Provisioning from the watch:** about every 70 s the helmet sweeps channels 2–13 and back to 1 (0.8 s each), sending `STATUS` with `STATUS_FLAG_SETUP`. The watch, already on the site Wi-Fi via its Settings app, answers with `WIFI_CONFIG` every 500 ms until it gets an `ACK`, after asking the wearer to agree. The helmet stays on that channel for 5 s after any packet from the watch, saves the settings and joins the network. The packet only travels over the paired, encrypted ESP-NOW link.

The hotspot stays on channel 1 for 60 s at a time so phones can find it, and stops sweeping while a phone is connected. In setup mode the helmet retries its saved Wi-Fi every 5 minutes.

3. **Planned, the other direction (helmet → watch):** if the helmet is on Wi-Fi and the watch is not, the watch (scanning channels) sends `PKT_WIFI_REQUEST`. The helmet replies with its saved settings in a `WIFI_CONFIG` packet; the watch asks the wearer, then joins through the factory firmware's own Wi-Fi function. This means nobody has to type a Wi-Fi password on the small watch screen. Not built yet; see HANDOFF.md step 5.

**Design decision (2026-11-12):** the **helmet** stays the MQTT gateway and the watch link stays **ESP-NOW** (already two-way). A watch-as-gateway and a Bluetooth link were considered and rejected: fall and gas alarms must reach the Control Room even when the watch is flat, being charged or not worn; the watch battery and the factory firmware's internal RAM are too limited for permanent Wi-Fi + MQTT + Bluetooth.

## 6. MQTT (Helmet → Server)

- **Broker:** built into the local server (port 1883, LAN only). Each helmet logs in with its own username/password and may only publish to its own topics.
- **Helmet ID:** e.g. `H001`.

| Topic | Direction | QoS | Retain | Content |
|---|---|---|---|---|
| `ssh/helmet/H001/telemetry` | helmet → server | 0 | no | routine data every 5 s |
| `ssh/helmet/H001/alarm` | helmet → server | 0* | no | alarm event (`pending` / `active` / `cleared`) |
| `ssh/helmet/H001/status` | helmet → server | 1 | yes | `online` / `offline` (Last Will) |
| `ssh/helmet/H001/cmd` | server → helmet | 1 | no | `ack`, `buzz`, `calibrate_gas` |

\* The helmet's MQTT library (PubSubClient) can only publish with QoS 0. Instead, the helmet keeps alarms in a queue and resends them once the connection is back.

Example telemetry payload:

```json
{
  "id": "H001", "ts": 1762761600,
  "temp": 33.0, "hum": 61, "heat_index": 34.2,
  "gas_mv": 812, "gas_ratio": 0.93, "gas_level": "normal",
  "lat": 24.4539, "lon": 54.3773, "gps_fix": true, "sats": 9,
  "wrist_link": true, "bpm": 88, "spo2": 97, "vital_valid": true, "vital_still": true,
  "bat_helmet": 78, "bat_wrist": 64, "rssi": -61
}
```

Example alarm payload:

```json
{
  "id": "H001", "ts": 1762761612,
  "code": "FALL_DETECTED", "severity": "critical", "state": "active",
  "value": 3.4, "gps_fix": true, "lat": 24.4539, "lon": 54.3773
}
```

## 7. Alarms and Initial Thresholds

The thresholds below are **starting values** and must be calibrated during testing.

| Code | Trigger (initial) | Severity | Helmet buzzer | To server |
|---|---|---|---|---|
| `FALL_DETECTED` | free fall < 0.4 g for ≥ 100 ms → impact > 2.5 g within 1 s → still for 2 s; not cancelled within 15 s | Critical | Emergency pattern | Yes |
| `IMPACT` | impact > 4 g without a fall pattern (head struck) | High | Warning pattern | Yes |
| `SOS` | SOS button on the wrist held for 3 s | Critical | Emergency pattern | Yes |
| `GAS_WARNING` | MQ-2 Rs/R0 ≤ 0.40 for 3 s | High | Warning pattern | Yes |
| `GAS_DANGER` | MQ-2 Rs/R0 ≤ 0.20 for 3 s | Critical | Emergency pattern | Yes |
| `HEAT_STRESS` | heat index ≥ 41 °C (DHT11) for 60 s | High | Warning pattern | Yes |
| `HR_ABNORMAL` | BPM < 50 or > 120 while still, for 30 s | High | Warning pattern | Yes |
| `SPO2_LOW` | SpO2 < 90 % while still, for 30 s | Critical | Emergency pattern | Yes |
| `WRIST_DISCONNECTED` | no ESP-NOW packet for 5 s | Medium | 1 beep | Yes |
| `BATTERY_LOW` / `WRIST_BATTERY_LOW` | helmet / wrist battery ≤ 20 % | Low | 2 beeps per minute | Yes |
| `BATTERY_CRITICAL` / `WRIST_BATTERY_CRITICAL` | battery ≤ 10 % | Medium | 3 beeps per minute | Yes |

`FALL_DETECTED`, `SOS` and `IMPACT` **stay active until acknowledged** by the Control Room (an SOS can also be cancelled by the wearer from the watch) (`IMPACT` also clears by itself after 30 s). All other alarms clear automatically when the condition returns to normal.

Notes:
- **MQ-2 R0** = Rs in clean air, so a ratio of 1.0 means clean air. R0 is calibrated automatically on the first boot after warm-up, or again with the `calibrate_gas` command.
- **MQ-2** needs about 3 minutes of warm-up after power-on; gas alarms are disabled during that time. A new module should be burned in for 24–48 hours before calibrating R0 in clean air.
- **MAX30102 on the wrist** is not a medical device; wrist SpO2 is less accurate than at the fingertip. Vital alarms only use readings flagged valid and taken while still.

### 7.1 Buzzer patterns

| Pattern | Sound |
|---|---|
| Emergency | fast continuous beeping (100 ms on / 100 ms off) until acknowledged |
| Fall countdown | one beep per second during the 15 s confirmation window |
| Warning | 3 beeps (300 ms) repeated every 5 s while the condition lasts |
| Info | 1–3 short beeps |

## 8. Local Server and Web App

| Part | Technology | Function |
|---|---|---|
| MQTT broker | Aedes (built into the Node.js server) | receives data from all helmets |
| Backend | Node.js (HTTPS + WebSocket + REST) | forwards live data to browsers, stores logs, sends commands |
| Database | SQLite (built into Node.js ≥ 22.5) | telemetry and alarm history |
| Frontend | Responsive web app (PWA) | **Control Room** view and **Worker** view |
| Notifications | Web Push (VAPID) + in-page sound / vibration | alarms even when the app is closed |

### 8.1 Control Room view
- All helmets: online/offline, batteries, sensors, vitals.
- Map of worker GPS positions (map background needs internet).
- Active-alarm panel with sound, **Acknowledge** (sends `ack` to the helmet to stop the buzzer and close FALL/SOS/IMPACT) and **Sound helmet** (locate).
- Alarm history.

### 8.2 Worker view (phone)
- Status of the worker's own helmet and watch: safety banner, vitals, gas, temperature, batteries.
- The worker's own alarms, with sound and vibration.

### 8.3 HTTPS and push notifications
- The server creates a **local certificate authority** once and a server certificate signed by it. Each phone installs the CA certificate once (from `http://<server-IP>:8090`).
- Web Push is delivered through the browser vendor's push service (Google / Apple / Mozilla), so **the server PC and the phones need internet access** for notifications while the app is closed. Without internet, alarms still show and sound while the app is open.
- On iPhone, notifications require adding the web app to the Home Screen (iOS 16.4+).

## 9. Helmet Power and Estimated Runtime

| Component | Current from battery (estimate) |
|---|---|
| MQ-2 heater through 5 V step-up | ~240 mA |
| ESP32-C5 + Wi-Fi + ESP-NOW (modem sleep off) | ~90–130 mA |
| ATGM336H | ~25–30 mA |
| MPU6050 + DHT11 | ~5 mA |
| Buzzer (only during alarms) | ~30 mA |
| **Normal total** | **~360–410 mA** |

Estimated runtime with 3000 mAh: **about 6–7 hours**. Verify by measuring the current on the prototype.

## 10. Component Placement on the Helmet

| Component | Location | Reason |
|---|---|---|
| ATGM336H + antenna | top of the shell, outside | antenna must face the sky |
| MQ-2 | outer side, behind a vented grille | needs airflow; the heater gets hot and must not touch the head or thin plastic |
| DHT11 | outer side, shaded from direct sun | measures ambient air, not head heat |
| MPU6050 | rigidly fixed to the shell | reads vibration/impact accurately |
| ESP32-C5, step-up, battery | enclosure at the back of the helmet | weight balance, easy charging |
| Buzzer | near the ear | clearly audible in noisy areas |

## 11. Open Decisions

1. **Wrist battery:** capacity and size of the LiPo.
2. **Server PC:** regular PC or mini-PC (e.g. Raspberry Pi) in the Control Room. Give it a **fixed IP address** (static IP or DHCP reservation), because the helmets connect to that IP.
3. **Number of helmets** in use at the same time.
4. **Hardware checks:** 32 kHz crystal pins and battery-sense circuit on the Waveshare ESP32-C5 schematic (see [02-wiring.md](02-wiring.md)).
