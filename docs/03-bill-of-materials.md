# Bill of Materials — Smart Safety Helmet

For **1 set** (1 helmet + 1 wrist device).

## Helmet

| No | Component | Specification | Qty | Status |
|---|---|---|---|---|
| 1 | Waveshare ESP32-C5-WIFI6-KIT-N16R8 | ESP32-C5, dual-band Wi-Fi 6, 16 MB flash, 8 MB PSRAM | 1 | Have |
| 2 | GY-521 MPU6050 | 6-axis accelerometer + gyro, I2C | 1 | Have |
| 3 | MQ-2 (module) | Flammable gas and smoke sensor, AO/DO outputs | 1 | Have |
| 4 | DHT11 (3-pin module) | Temperature and humidity | 1 | Installed (works) |
| 5 | ATGM336H | GPS + BDS dual mode, UART, with antenna | 1 | Installed (works) |
| 6 | LiPo battery | 3.7 V 3000 mAh, MX1.25 connector | 1 | Have |
| 7 | Step-up module | MT3608 (adjustable) or fixed 5 V, ≥ 500 mA | 1 | Have |
| 8 | Active buzzer | 5 V | 1 | Installed (works) |
| 9 | NPN transistor | S8050 or 2N2222 | 1 | Installed |
| 10 | Diode | 1N4148 | 1 | Installed |
| 11 | Resistor 1 kΩ | transistor base | 1 | Installed |
| 12 | Resistor 10 kΩ | MQ-2 voltage divider (R1) | 1 | Needed |
| 13 | Resistors 15 kΩ + 3.3 kΩ | MQ-2 voltage divider, in series = 18.3 kΩ (an 18 kΩ alone also works) | 1 each | Have |
| 14 | ~~Resistor 100 kΩ~~ | ~~battery voltage divider~~: **not needed**, the board measures the battery itself (GPIO6) | 0 | — |
| 15 | Capacitor 100 nF | MQ-2 ADC filter (optional) | 1 | Needed |
| 16 | SPST slide/toggle switch | ≥ 1 A | 1 | Needed |
| 17 | MX1.25 2-pin connector + wire | battery Y-cable | 1 | Needed |
| 18 | Safety helmet | per site standard | 1 | Needed |
| 19 | Enclosure + perfboard | electronics box at the back of the helmet | 1 | Needed |
| 20 | Wire, headers, heat-shrink | — | — | Needed |

## Wrist Device

| No | Component | Specification | Qty | Status |
|---|---|---|---|---|
| 1 | Waveshare ESP32-S3-Touch-AMOLED-1.8 (V2) | ESP32-S3, 1.8" AMOLED touch, IMU, RTC, AXP2101 PMU | 1 | Have |
| 2 | MAX30102 | Pulse oximeter sensor (BPM and SpO2), I2C | 1 | Have |
| 3 | LiPo battery | 3.7 V, capacity not decided | 1 | **Not decided** |
| 4 | Strap and case | holds the sensor firmly against the skin, blocks outside light | 1 | Needed |

## Control Room Server

| No | Component | Notes | Qty | Status |
|---|---|---|---|---|
| 1 | PC / mini-PC | runs the Node.js server (broker + web app), fixed IP address | 1 | **Not decided** |
| 2 | Router / access point | must provide **2.4 GHz** Wi-Fi | 1 | Needed |

## Tools

- Multimeter (required, to set the step-up to 5.0 V and check ADC voltages)
- Soldering iron and solder
- USB-C cable (data, not charge-only)
