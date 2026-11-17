# Helmet Firmware (ESP32-C5)

Firmware for the Smart Safety Helmet. Specification: [docs/01-system-specification.md](../../docs/01-system-specification.md) · Wiring: [docs/02-wiring.md](../../docs/02-wiring.md)

## Files

| File | Content |
|---|---|
| `helmet.ino` | setup, sensor task (100 Hz), network loop, status LED, serial commands |
| `config.h` | **all settings**: Wi-Fi, MQTT, wrist MAC, pins, alarm thresholds |
| `protocol.h` | ESP-NOW packet format. **Must be identical** in the wrist app |
| `app_state.h` | state shared between tasks |
| `sensors.*` | MPU6050 + fall detection, MQ-2, DHT11, GPS, battery |
| `alarms.*` | alarm engine (thresholds, hysteresis, latching, acknowledge) + buzzer patterns |
| `espnow_link.*` | encrypted link with the wrist device |
| `wifi_manager.*` | Wi-Fi settings in flash, station mode, setup hotspot + web page, receiving Wi-Fi from the watch |
| `mqtt_link.*` | MQTT to the local server, alarm queue while offline |

## Arduino IDE setup

**Board:** ESP32 Arduino core **3.3.x** (compile-tested with 3.3.12) → select **ESP32C5 Dev Module**.

| Tools menu | Value |
|---|---|
| Flash Size | 16MB (128Mb) |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
| PSRAM | Enabled |
| USB CDC On Boot | **Disabled**: the Waveshare board's USB-C goes through a CH343 USB-to-UART chip to UART0. With "Enabled" the Serial Monitor stays silent. |

With the default partition (1.3 MB) the sketch already uses 88 % of the space; use the 3 MB partition above to leave room for future features.

**Libraries** (Library Manager):

| Library | Tested version |
|---|---|
| PubSubClient (Nick O'Leary) | 2.8 |
| ArduinoJson (Benoit Blanchon) | 7.4.3 |
| DHT sensor library (Adafruit) + Adafruit Unified Sensor | 1.4.7 |
| TinyGPSPlus (Mikal Hart) | 1.0.3 |

The MPU6050 is read directly through its I2C registers, so no MPU library is needed.

## First steps

1. Open `config.h` and check:
   - `HELMET_ID`, `MQTT_USER`, `MQTT_PASSWORD` (must match `helmets` in `server/config.json`)
   - `ESPNOW_PMK` (**exactly 16 characters**, identical in the wrist app). The watch is **not** set in `config.h`: the helmet is unpaired by default; pair it with `pair <watch MAC> <32 hex key>` or the wizard on the dashboard's USB setup page (see "Serial Monitor commands").
   - `SETUP_AP_PASSWORD`: password of the setup hotspot (change it)
   - The Wi-Fi name/password are **not** in `config.h`; see "Wi-Fi setup" below.
2. Upload, then open the Serial Monitor (115200) and note the `Helmet MAC ...` line. It goes into the wrist app's configuration.
3. Give the helmet its Wi-Fi (next section).
4. Leave the helmet on for **3 minutes in clean air**. The gas sensor R0 is calibrated automatically on the first boot and stored in flash.
   **Important:** if the firmware ran before the MQ-2 was wired, it calibrated R0 from a floating pin and stored a wrong value. After wiring the MQ-2, warm it up 3 minutes in clean air and send `cal` on the Serial Monitor.
5. Battery level needs no wiring: the board's own divider on GPIO6 is used (wiring §1.8). Run `diag` to check all sensors: GPS data flow, a DHT11 read, raw ADC and the I2C bus.

## Wi-Fi setup

The Wi-Fi name, password and server address are stored **in the helmet's flash**, not in the code. The helmet enters **setup mode** when it has no saved Wi-Fi, or when the saved Wi-Fi has been unreachable for 2 minutes. The LED then blinks slowly purple.

**Option A: phone or PC (works now)**
1. Connect to the Wi-Fi hotspot **`SSH-H001-Setup`** (password = `SETUP_AP_PASSWORD` in `config.h`, default `helmet-setup`).
2. The setup page usually opens by itself; if not, browse to **http://192.168.4.1**.
3. Pick the **2.4 GHz** network, type its password, check the Control Room server IP, then **Save and connect**.
4. The hotspot closes and the helmet joins the Wi-Fi. If the details were wrong, the hotspot comes back after about 2 minutes.

**Option B: from the watch (once the watch app exists)**
The watch joins Wi-Fi in its own Settings app. When the helmet is in setup mode it briefly sweeps channels 1–13 about every 70 s, announcing that it needs Wi-Fi. The watch app answers with its Wi-Fi name, password and server address over **encrypted ESP-NOW** (paired MAC only). The helmet saves them, confirms, and joins. Packet format: `WifiConfigPkt` in `protocol.h`.

While the setup hotspot is parked on channel 1 (60 s at a time) it is easy for a phone to find. Once a phone is connected, the helmet stops sweeping.

Serial commands: `wifi` shows the settings, `setup` opens the setup hotspot, `wifireset` erases the saved Wi-Fi.

## Status LED (onboard)

| Colour | Meaning |
|---|---|
| Blinking red | an alarm is active / suspected fall |
| Slow purple blink | Wi-Fi setup mode (hotspot `SSH-<ID>-Setup` open) |
| Blinking blue | not connected to the MQTT server |
| Yellow | gas sensor warming up |
| Green | normal |

## Serial Monitor commands

| Command | Function |
|---|---|
| `info` | show all sensor values and status |
| `cal` | recalibrate gas R0 (do it in clean air) |
| `sos` | test the SOS alarm without the wrist device |
| `ack` | acknowledge alarms (as if from the Control Room) |
| `buzz` | sound the buzzer for 3 seconds |
| `log` / `log on` / `log off` | background log lines (MQTT, ESP-NOW, alarms, Wi-Fi events): **off by default**; answers to commands always print |
| `pair <watch MAC> <32 hex key>` / `unpair` | pair with a watch (kept in flash; unpaired by default). Use the same key on the watch |
| `buzzstop` | stop the locate / test buzzer (an active alarm needs `ack`) |
| `status` | all helmet data as one line of JSON |
| `mpu` | 30 s monitor of the acceleration and the fall-detector phase |
| `diag` | GPS, DHT11, raw ADC and I2C diagnostics |
| `hold` / `release` | keep GPIO10 HIGH for measuring the buzzer circuit (max 10 min) |
| `wifiscan` | scan 2.4 GHz networks, one line of JSON (`{"scan":[{"ssid","rssi","ch","open"}]}`) |
| `server <ip>[:port]` | save the Control Room server address |
| `wifiset {"ssid":"..","pass":"..","host":"..","port":1883}` | save Wi-Fi and server (used by the dashboard's USB setup page) |
| `wifi` | show saved Wi-Fi, server and mode |
| `setup` | open the Wi-Fi setup hotspot (keeps the saved Wi-Fi) |
| `wifireset` | erase the saved Wi-Fi and open the setup hotspot |

## MQTT

| Topic | Content |
|---|---|
| `ssh/helmet/<ID>/telemetry` | routine data every 5 seconds |
| `ssh/helmet/<ID>/alarm` | alarm events: `state` = `pending` / `active` / `cleared` |
| `ssh/helmet/<ID>/status` | `online` / `offline` (retained, Last Will) |
| `ssh/helmet/<ID>/cmd` | commands from the Control Room |

Commands to the helmet (published to the `cmd` topic, normally by the Control Room dashboard):

```json
{"cmd":"ack"}                    // stop the buzzer, close FALL/SOS/IMPACT alarms
{"cmd":"buzz","seconds":5}       // sound the buzzer to locate the helmet
{"cmd":"calibrate_gas"}          // recalibrate gas R0
```

PubSubClient can only *publish* with QoS 0. That is why alarms go into a queue (32 events) and are resent once MQTT reconnects, so alarms are not lost during a short Wi-Fi drop.

## Fall detection flow

1. Free fall (|a| < 0.4 g) for ≥ 100 ms.
2. Impact > 2.5 g within 1 second.
3. Still (|a − 1 g| < 0.3 g) for 2 seconds.
4. `FALL_DETECTED` goes **pending**: the buzzer beeps every second and the watch shows a 15-second countdown.
5. If the worker presses **"I'M OK"** the alarm is cancelled; otherwise it becomes **active** (critical) and is sent to the Control Room and phones.

An impact > 4 g without a fall pattern raises an `IMPACT` alarm.

## Not tested yet

This firmware has **only been compile-tested**, not run on the real board. To test on hardware:
- each sensor with the real wiring
- fall-detection thresholds (e.g. drop the helmet onto a mat from different heights)
- MQ-2 gas calibration
- ESP-NOW with the watch's Safety Helmet app
- actual current draw (Wi-Fi modem sleep is disabled so ESP-NOW packets are not missed, which costs power)
