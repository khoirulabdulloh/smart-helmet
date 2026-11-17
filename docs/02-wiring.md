# Wiring — Smart Safety Helmet

Document version: 0.2 (draft) · Date: 2026-11-11

> **Important:** the helmet pins and header order follow **Waveshare's official ESP32-C5-WIFI6-KIT pinout** (board seen from the top, antenna up, USB-C ports down). Left header top to bottom: 3V3, RST, GPIO2, 3, 0, 1, 6, 7, 8, 9, 10, 26, 25, 5V, GND, VBAT. Right header: GND, TX (GPIO11), RX (GPIO12), GPIO24, 23, 15, 27, 4, 5, NC, GPIO28, GND, GPIO14, 13, GND, VBAT. All ESP32 GPIO logic is **3.3 V — never feed 5 V into a GPIO pin**.

---

## 1. Helmet — Waveshare ESP32-C5-WIFI6-KIT-N16R8

**Full wiring diagram:** [04-helmet-wiring-diagram.svg](04-helmet-wiring-diagram.svg) (open in a browser; prints on A4/A3 landscape).

![Helmet wiring diagram](04-helmet-wiring-diagram.svg)

### 1.1 Pin map

| GPIO | ESP32 function | Connected to | Notes |
|---|---|---|---|
| **GPIO8** | I2C SDA | MPU6050 SDA | |
| **GPIO9** | I2C SCL | MPU6050 SCL | |
| **GPIO1** | ADC1_CH0 | MQ-2 AO **through a voltage divider** | Divider is mandatory. Free because the 32 kHz crystal is not fitted (note C) |
| **GPIO6** | ADC1_CH5 | **Battery sense, ON THE BOARD** | Waveshare's own divider: BAT → R10 200k → GPIO6 → R16 100k → GND. Nothing to wire. Do not use GPIO6 for anything else |
| GPIO5 | ADC1_CH4 | spare | No external battery divider needed any more |
| **GPIO4** | Digital I/O | DHT11 DATA | 10 kΩ pull-up to 3.3 V (usually already on 3-pin modules) |
| **GPIO24** | UART1 RX | ATGM336H **TX** | Crossed: module TX → ESP RX |
| **GPIO23** | UART1 TX | ATGM336H **RX** | Crossed: module RX ← ESP TX. Optional: the firmware only listens to the GPS |

> Pins updated on 2026-11-16 to match the built helmet (DHT11 and GPS RX were swapped compared with the first draft; both pins are equally suitable).
| **GPIO10** | Digital output | Buzzer transistor base (through 1 kΩ) | |
| GPIO27 | — | Onboard RGB LED | Already on the board, used as status LED |

**Pins deliberately NOT used:**

| Pin | Reason |
|---|---|
| GPIO2, 3, 7, 25, 26, 28 (and 27) | *Strapping pins*: their level at boot selects the boot mode. An external load can stop the board from booting. |
| GPIO11, 12 | UART0 (serial log/debug) |
| GPIO13, 14 | USB D−/D+ (USB-C port for uploading) |
| GPIO15 | Used by PSRAM on the N16R8 variant |

### 1.2 Power diagram

```
                      ┌──────────── MAIN SWITCH (SPST) ─────────────┐
 LiPo 3.7V 3000mAh ───┤ (+)                                          │
   (+) red            └──────┬──────────────────────────────────────┘
                             │
             ┌───────────────┴────────────────┐
             ▼                                ▼
   MX1.25 battery connector         Step-up (MT3608 / 5V module)
   Waveshare ESP32-C5                VIN+            VOUT+ ──► 5V RAIL
             │                       VIN−            VOUT−      ├──► MQ-2 VCC
             │                                                   └──► Buzzer (+)
             ├──► 3V3 pin ──► DHT11 VCC, MPU6050 VCC, ATGM336H VCC
             │
 LiPo (−) black ──► COMMON GND: board, step-up VIN−/VOUT−, all sensors, transistor emitter
```

- **Set the step-up to 5.0 V with a multimeter BEFORE connecting the MQ-2.** MT3608 modules often ship with an output far above 5 V.
- **All grounds must be connected together.** Without a common ground the MQ-2 ADC reading is invalid.
- The **main switch** disconnects the battery from both the board and the step-up, so the MQ-2 (~240 mA) does not drain the battery while the helmet is stored.
- **Charging:** the battery charges through the board's USB-C. Because the switch sits between battery and board, **the switch must be ON while charging**.
- To feed both the step-up and the MX1.25 connector from the battery, make a Y-cable from the battery with a 2-pin MX1.25 plug. **Check the board connector's polarity** before plugging in: JST/MX battery leads are not standardised.

### 1.3 MQ-2 (gas)

```
 5V RAIL ──────────► MQ-2 VCC
 GND ──────────────► MQ-2 GND
 MQ-2 AO ──[R1 10kΩ]──┬──► GPIO1 (ADC)
                      │
                   [R2 15kΩ]
                      │
                   [R3 3.3kΩ]     R2 + R3 in series = 18.3 kΩ
                      │
                     GND
 MQ-2 DO ── not used
```

- Voltage at GPIO1 = AO × 18.3k / (10k + 18.3k) → 5.0 V becomes **about 3.23 V**, safe for the ESP32.
- The built helmet uses **15k + 3.3k in series** because no 18k was available (an 18k alone works the same; then set `MQ2_DIVIDER_RATIO` to 28/18).
- **Before connecting GPIO1**, power the MQ-2 from 5 V and measure the divider's middle point: it must be **≤ about 3.2 V**.
- Add a **100 nF** capacitor from GPIO1 to GND to reduce noise (optional, recommended).
- The firmware multiplies the ADC value back (`MQ2_DIVIDER_RATIO` = 28.3/18.3) to get the real AO voltage.

### 1.4 MPU6050 (GY-521)

| GY-521 | Connect to |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCL | GPIO9 |
| SDA | GPIO8 |
| INT | not used (the firmware polls the MPU6050) |
| AD0 | GND (or leave open; I2C address = 0x68) |
| XDA, XCL | not used |

The GY-521 module has its own regulator and I2C pull-ups, so it is safe at 3.3 V.

### 1.5 DHT11

| DHT11 (3-pin module) | Connect to |
|---|---|
| VCC (+) | 3V3 |
| DATA (out) | GPIO4 |
| GND (−) | GND |

For a bare 4-pin DHT11: add a **10 kΩ resistor from DATA to 3V3** and leave pin 3 unconnected.

### 1.6 ATGM336H (GPS + BDS)

| ATGM336H | Connect to |
|---|---|
| VCC | 3V3 |
| GND | GND |
| TX | GPIO24 (ESP RX) |
| RX | GPIO23 (ESP TX, optional) |
| PPS | not used |

- Default **9600 baud**, NMEA output.
- The ceramic/active antenna must face up (the sky). The first fix takes about 30 s or more outdoors.

### 1.7 Buzzer

An **active** buzzer (has its own oscillator and sounds with plain DC), powered from 5 V for more volume and switched by an NPN transistor because a GPIO cannot supply the buzzer current.

```
 5V RAIL ──┬─────────► Buzzer (+)
           │              Buzzer (−) ──┐
           └──|◄|── D1 1N4148 ─────────┤   (cathode to 5V, anode to collector)
                                       │
                                 C (collector)
 GPIO10 ──[R3 1kΩ]──► B (base)   Q1 S8050 / 2N2222 (NPN)
                                 E (emitter)
                                       │
                                      GND
```

- **D1** protects the transistor from the buzzer coil's reverse voltage spike.
- GPIO10 HIGH = buzzer on.

### 1.8 Battery sense (built into the board, nothing to wire)

From the official schematic (`ESP32-C5-WIFI6-KIT-NXRX-Schematic.pdf`, block "BAT"):

```
 BAT (battery +) ──[R10 200kΩ]──┬──► BAT_ADC ──[R39 0Ω]──► GPIO6 (ADC1_CH5)
                                │
                            [R16 100kΩ]   ║ C14/C15 100nF to GND
                                │
                               GND
```

- 4.2 V (full) becomes 1.4 V at GPIO6. Firmware: battery voltage = ADC voltage × 3.
- Measured on the helmet (2026-11-16): 1368 mV → **4.10 V (90 %)**.
- The early design had an external 100k/100k divider on GPIO5. It is **not needed**: remove it.

### 1.9 Hardware facts from the Waveshare schematic

- **A. Battery connector:** J1, PH1.25 2-pin (MX1.25-style). Check the +/− marking before plugging in; battery leads are not standardised.
- **B. Charger:** ETA6098 charges the LiPo from USB-C (red LED3 = charging). It has no fuel gauge; the battery level comes from the GPIO6 divider above.
- **C. 32 kHz crystal (Y1) is not fitted**, so GPIO0 and GPIO1 are free. GPIO1 is used for the MQ-2.
- **D. Board 5V pin:** a power-path MOSFET (Q2) feeds the 5V rail from the **battery** when USB is unplugged, so on battery the "5V" pin carries only the battery voltage (3.0–4.2 V), not 5 V. The MQ-2 and buzzer **must** be powered from the step-up.
- **E. Battery on the header:** pin 16 of both headers is BAT (raw battery voltage).

---

## 2. Wrist Device — Waveshare ESP32-S3-Touch-AMOLED-1.8

The AMOLED display, touch, IMU, RTC, PMU and IO expander are **built into the board**. The only external part is the **MAX30102**.

### 2.1 Internal board pins (do not use for other parts)

| GPIO | Internal function |
|---|---|
| GPIO4–7, GPIO11, GPIO12 | AMOLED display (QSPI) |
| GPIO15 (SDA), GPIO14 (SCL) | Internal I2C bus: touch, IMU QMI8658, RTC, PMU AXP2101, IO expander TCA9554 (0x20) |
| GPIO21 | Touch interrupt |
| GPIO1–3 | microSD slot |
| GPIO8–10, 16, 45, 46 | ES8311 audio |
| GPIO0 | BOOT button |

Source: `pin_config.h` in Waveshare's official Arduino examples (repo `waveshareteam/ESP32-S3-Touch-AMOLED-1.8`) and the official BSP. The Arduino core's board definition lists SDA/SCL the other way round (SDA 14, SCL 15); the Waveshare BSP is authoritative.

**Two hardware revisions:** the original uses an SH8601 display + FT3168 touch (0x38); V2 uses a CO5300 + CST820 touch (0x15). **The board in this project is V2** (detected over serial on 2026-11-11).

### 2.2 MAX30102

The MAX30102 connects to the **same I2C bus** through the board's external I2C pads.

| MAX30102 | Connect to |
|---|---|
| VIN | 3V3 |
| GND | GND |
| SDA | SDA (GPIO15), board I2C pad |
| SCL | SCL (GPIO14), board I2C pad |
| INT | not used (the firmware polls the sensor FIFO) |

- MAX30102 I2C address = **0x57**; it does not clash with the board's internal devices (confirmed on the real board).
- **Cheap purple modules:** many MAX30102 modules pull the I2C lines up to 1.8 V. If I2C reads fail or are unstable, remove the module's pull-up resistors (the board bus already has pull-ups to 3.3 V).
- **Placement:** sensor against the skin on the underside of the wrist, strap snug, shielded from outside light (a black ring around the sensor).

### 2.3 Power

The LiPo battery plugs into the onboard battery connector. Charging and battery percentage are handled by the AXP2101 on the board.

---

## 3. Recommended Assembly and Test Order

1. Set the step-up to **5.0 V** (no load) and measure it with a multimeter.
2. Wire power: battery → switch → board + step-up. Measure 3.3 V and 5 V.
3. Add and test one part at a time, with a simple test sketch for each:
   1. MPU6050 → I2C scanner finds 0x68.
   2. DHT11 → temperature and humidity read correctly.
   3. ATGM336H → NMEA sentences appear on serial (test outdoors).
   4. MQ-2 → check the voltage on GPIO6 **never exceeds 3.3 V** before connecting, then read the ADC.
   5. Buzzer → sounds when GPIO10 is HIGH.
4. Wrist device: the Safety Helmet app's diagnostics show the MAX30102 (0x57) as detected.
5. Test ESP-NOW helmet ↔ wrist, then Wi-Fi + MQTT to the local server.
