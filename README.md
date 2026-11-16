# Smart Safety Helmet for Workers

A smart safety helmet that monitors environmental hazards and the worker's condition, and sends real-time alarms to the worker's phone and the Main Control Room.

> **Continuing this project in a new session or on another PC?** Read [HANDOFF.md](HANDOFF.md) first. Changes are listed in [CHANGELOG.md](CHANGELOG.md).

## Features

- **Fall and impact detection** (MPU6050), with an "I'M OK" confirmation on the watch
- **Flammable gas and smoke detection** (MQ-2)
- **Temperature and humidity** for heat-stress warnings (DHT11)
- **GPS + BeiDou location** with every alarm (ATGM336H)
- **Heart rate and SpO2** from the wrist watch (MAX30102)
- **SOS button** on the AMOLED touch screen
- **Buzzer** alarm on the helmet
- **Web app** for the Control Room and workers' phones, through a local server (MQTT + HTTPS + push)

## Devices

| Device | Board | Role |
|---|---|---|
| Helmet | Waveshare ESP32-C5-WIFI6-KIT-N16R8 | Environment sensors + Wi-Fi/MQTT gateway |
| Wrist watch | Waveshare ESP32-S3-Touch-AMOLED-1.8 (V2) | Keeps its factory launcher; adds a Safety Helmet app (BPM/SpO2, alarms, SOS) |
| Server | Local PC in the Control Room | Node.js: MQTT broker + dashboard + worker web app |

Helmet ↔ watch: **ESP-NOW**. Helmet → server: **Wi-Fi 2.4 GHz + MQTT**.

## Repository layout

| Folder | Content |
|---|---|
| [docs/](docs/) | [System specification](docs/01-system-specification.md), [wiring](docs/02-wiring.md), [helmet wiring diagram](docs/04-helmet-wiring-diagram.svg), [bill of materials](docs/03-bill-of-materials.md) |
| [firmware/helmet/](firmware/helmet/README.md) | Helmet firmware (Arduino, ESP32-C5) |
| [firmware/wrist-app/](firmware/wrist-app/README.md) | Watch "Safety Helmet" app inside the factory launcher (ESP-IDF) |
| `firmware/wrist/` | Superseded standalone Arduino watch firmware: **do not flash** (it erases the factory launcher) |
| [server/](server/) | Local Control Room server, dashboard, worker web app, helmet simulator |

## Status

- [x] Specification and wiring (v0.2)
- [x] Helmet firmware: compiles, not yet tested on hardware
- [x] Server and web app: end-to-end tested with the simulator
- [x] Watch factory firmware restored
- [x] Safety Helmet app inside the watch's factory launcher (ESP-IDF): builds, not yet flashed
- [ ] Hardware integration and sensor calibration
