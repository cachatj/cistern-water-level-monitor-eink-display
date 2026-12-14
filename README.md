# Cistern Water Level Monitor

This repository contains the firmware and hardware documentation for the "Cistern Water Level Monitor" project. This system utilizes a solar-powered outdoor ESP32 sensor node to track cistern water levels and localized rainfall. The data goes to an indoor e-ink dashboard. The dashboard joins the home Wi-Fi network and publishes the readings to Apple Home. A small OLED inside the outdoor box shows the node's status on demand, so it can be checked without a computer.

## System Architecture

The project is split into two primary nodes:
*   **Node 1 (Outdoor Publisher):** A solar-powered ELEGOO ESP32.
    *   It collects sensor data, spends most of its time in deep sleep to save power, and sends JSON payloads to Node 2 over **ESP-NOW only**.
    *   It never joins Wi-Fi, because connecting to a router on every wake would drain the battery, and a sleeping device can't answer HomeKit.
    *   A 0.96" OLED inside the enclosure, behind the clear lid, is its **status display**. Press the ESP32's BOOT button and it shows tank %, battery % (flashing while charging) and the Wi-Fi link for 60 seconds.
    *   It works out the tank level itself and sends it as `level_pct`. It also gets its settings and firmware updates from the CrowPanel over ESP-NOW.
*   **Node 2 (Indoor Subscriber and Wi-Fi Bridge):** An ELECROW CrowPanel 5.79" E-Ink Display (ESP32-S3), powered over USB and always on.
    *   It receives Node 1's ESP-NOW payloads, updates the dashboard and logs every reading to its microSD card.
    *   It stays joined to the home 2.4 GHz IoT Wi-Fi network and publishes the readings to Apple Home through HomeSpan.
    *   It serves an **admin web page** at `http://192.168.194.113:8080/`, with status, charts, the CSV download, settings and firmware updates for both boards. See [Admin Page](#admin-page-crowpanel) and [how_to_update_OTA.md](how_to_update_OTA.md).

## Network Setup (Wi-Fi and ESP-NOW)

Only the CrowPanel joins Wi-Fi. The outdoor node talks to it over ESP-NOW, a direct radio link that doesn't go through the router.

1.  **2.4 GHz only:** ESP32 radios can't use 5 GHz. The IoT network must have a 2.4 GHz band. If the router uses one network name for both bands, that's fine.
2.  **Fixed channel:** In the router, set the 2.4 GHz channel to **1, 6, or 11** instead of auto.
    *   While the CrowPanel is joined to Wi-Fi, its radio stays on the router's channel.
    *   ESP-NOW only works when the sender is on that same channel, so the outdoor node is set to it in firmware.
    *   If a send fails, the outdoor node tries channels 1–13 until the CrowPanel acknowledges, then takes the exact channel from the CrowPanel's reply. It never joins the network.
3.  **CrowPanel MAC:** The CrowPanel prints its MAC address when it joins Wi-Fi. Enter that address in the outdoor node's firmware as its ESP-NOW peer.
4.  **Credentials stay out of GitHub:** The network name, password, channel and CrowPanel MAC live in `include/secrets.h` in each repo.
    *   That file is listed in `.gitignore`.
    *   Commit a `secrets.example.h` with placeholder values instead.
5.  **Reliable receiving:** On the CrowPanel, turn off Wi-Fi power saving with `WiFi.setSleep(false)`. Otherwise it can miss ESP-NOW packets. It runs on USB power, so the extra draw doesn't matter.
6.  **Smart-home apps:** HomeSpan works with Apple Home only. Google Home support needs a different approach and is an open decision.
7.  **Separate subnets:** The router puts devices on this SSID onto more than one subnet. The CrowPanel and the node can land on different ones (for example 192.168.194.x and 192.168.251.x; the CrowPanel is at 192.168.194.113 as of December 2026), and traffic between them is blocked.
    *   ESP-NOW doesn't go through the router, so it isn't affected.
    *   This is why node firmware updates travel over ESP-NOW and not HTTP.
8.  **Status display's Link line:** The outdoor node shows `OK ch <n>` when the CrowPanel acknowledged its last ESP-NOW packet, and `None` when it didn't. The CrowPanel only listens on the router's channel while it is joined to that network, so an acknowledgment means the readings are reaching the home network.

## Hardware Manifest

### In Hand

| Part | Qty | Role | Notes |
|---|---|---|---|
| ELEGOO ESP-32 Development Board (USB-C, CP2102) | 3 | Outdoor publisher (Node 1) | 1 in use, 2 spares |
| ELECROW CrowPanel ESP32 5.79" E-Paper HMI (272×792, SPI) | 1 | Indoor subscriber (Node 2) | ESP32-S3, USB-C powered |
| ELEGOO 0.96" OLED (SSD1306, I2C, white) | 3 | Status display inside the outdoor box | 1 in use, 2 spares. Off except for 60 s after a BOOT press, so it barely affects the power budget. |
| JSN-SR04T-V3.0 Waterproof Ultrasonic Module (21–600 cm) | 2 | Distance to water surface | 1 spare. ~21–25 cm blind zone. Run at 5 V. |
| MISOL Tipping-Bucket Rain Gauge (weather station spare part) | 1 | Localized rainfall | Reed switch on an RJ11 plug; vendor spec 0.3 mm per tip |
| EverExceed 5W 5V USB Solar Panel (IP65, 9.8 ft cable, 360° bracket) | 1 | Charging source | Security-camera panel; ends in a USB plug |
| TP4056 Type-C Li-ion Charging Module **with protection** (5 V in, 1 A charge) | 5 | Charges the 18650 cells from the panel | 1 in use, 4 spares. B+/B− go to the cells; OUT+/OUT− carry battery voltage (3.0–4.2 V) through the protection circuit to the load. |
| RTHIEAI IP67 Junction Box, 150×100×70 mm | 1 | Enclosure | Hinged clear cover (the OLED is read through it), mounting plate, wall brackets |
| PIONFYNES PG7 Nylon Cable Glands (3–6.5 mm cable) | 20 | Cable entries | 3 needed: solar, ultrasonic probe, rain gauge |
| EPLZON Solderable Mini Breadboard PCB, 2.0" × 1.5" (17 columns, rows A–J) | 12 | Field junction board | One board holds the resistors and the shared 5V, 3V3 and GND connections (see Assembly). 11 spares. |
| ESP32 30-pin screw-terminal adapter | 1 | Holds the ESP32 | Every pin has a labeled screw terminal, so field wires clamp in without Dupont connectors. Each block also has one unlabeled screw at the top. Leave it empty. |
| DEYUE 1% Metal Film Resistor Kit, 0 Ω–1 MΩ | 605 pcs | Dividers and pull-ups | Supplies the 1 kΩ, 2.2 kΩ, 10 kΩ, 22 kΩ, and 100 kΩ values used below (four 100 kΩ). It has no 2 kΩ, so the 2 kΩ is made from 2.2 kΩ and 22 kΩ in parallel. |
| TODOELEC 360-pc Dupont Jumper Kit (M-F / M-M / F-F, 10/20/30 cm) | 1 | Bench wiring | |

### Ordered (Awaiting Delivery)

| Part | Qty | Role | Check on Arrival |
|---|---|---|---|
| 18650 Li-ion cells, same model and same charge state | 2 | Energy storage (wired in parallel, 3.0–4.2 V) | Each cell should read within ~0.1 V of the other before they go in the holder together. |
| 2-slot 18650 holder wired in **parallel** | 1 | Holds the cells; connects to TP4056 B+/B− | With both cells installed, the leads must read ≤4.2 V. A series-wired holder reads ~7–8.4 V and would destroy the TP4056. |
| Pololu U3V16F5 5V Step-Up Regulator | 1 | Makes a true 5 V rail from the 3.0–4.2 V battery for the ESP32 VIN pin and the JSN-SR04T (see Design Changes #2) | The header pins come loose, so solder them on first. The board has no reverse-polarity protection, so check VIN/GND polarity before applying power. With 3.7–4.2 V on VIN and nothing on the output, VOUT should read 4.8–5.2 V. |

### Still Needed

| Part | Qty | Why |
|---|---|---|
| 830-point solderless breadboard | 1 | Bench testing (skip if you already own one) |

### Removed From the Original Design

*   **1N5819 Schottky diode:** Not needed. When the panel stops producing, the TP4056 enters sleep mode and battery drain back through it is under 2 µA (per the TP4056 datasheet). The diode would only cost ~0.3 V of charging headroom.

## Design Changes vs. the Original Schematic

The earlier wiring schematics (`wiring schematic.jpeg`, `wiring schematic 2.jpeg`) are out of date on the points below.

1.  **JSN-SR04T Echo needs a voltage divider.** Powered at 5 V, the Echo pin outputs 5 V pulses. ESP32 GPIOs are 3.3 V only. Echo now passes through a 1 kΩ / 2 kΩ divider (≈3.3 V) before D18 (GPIO 18). The kit has no 2 kΩ, so it is a 2.2 kΩ and a 22 kΩ in parallel (exactly 2.0 kΩ). A 2.2 kΩ alone would put about 3.44–3.57 V on the pin, too close to the ESP32's 3.6 V limit. Trig can be driven directly from D5 (GPIO 5), because 3.3 V reads as HIGH.
2.  **The battery cannot feed the ESP32's VIN pin directly.** TP4056 OUT+ is the battery voltage (3.0–4.2 V), not 5 V. On the VIN pin it goes through the dev board's AMS1117 3.3 V regulator, which needs ~1 V of headroom, so the ESP32 browns out under Wi-Fi load. The JSN-SR04T on the same "5V" pin would also only see 3–4 V, where its range and reliability drop. Fix: a Pololu U3V16F5 boost regulator between TP4056 OUT+ and the 5 V rail. The 5 V rail then behaves the same in the field as it does on USB during bench testing.
3.  **Solar input.** The EverExceed panel is a 5 V USB camera panel. Its plug will not pass through a PG7 gland, so cut it off, pass the cable through the gland, and solder it to TP4056 IN+/IN−. The 1N5819 diode has been removed (see above).
4.  **Board layout.** The EPLZON boards are 2.0" × 1.5", so the single-board layout in the old schematic will not fit. The ESP32 stays on its screw-terminal adapter, and the TP4056 and U3V16F5 mount as modules. One EPLZON board becomes a junction board that holds the resistors and the shared 5V, 3V3 and GND connections (see Assembly).
5.  **Rain gauge connector and pull-up.** The gauge ends in an RJ11 plug, and the reed switch is on the two center conductors. Add an external 10 kΩ pull-up to 3.3 V on D27 (GPIO 27) so the input stays defined in deep sleep.
6.  **OLED status display in the field build.** The 0.96" OLED on I2C (D21/D22) is no longer bench-only.
    *   It mounts inside the box, behind the clear lid.
    *   It shows **Dist** (cm), **Batt** (%, flashing while charging) and **WiFi** (the network name, or None) for 60 seconds after the ESP32's BOOT button is pressed. It is off the rest of the time.
7.  **Solar-sense divider on D35.** A 100 kΩ / 100 kΩ divider from TP4056 IN+ to D35 (GPIO 35) lets the firmware see the panel voltage. That is how it knows the battery is charging.
    *   A panel at 6.0 V gives 3.0 V at the pin.
    *   It draws from the panel only, never from the cells.

## Pin Map (Outdoor ESP32)

The wiring guides use the **board labels** printed next to each pin on the ELEGOO board (30-pin layout). On this board, D*n* is GPIO *n*: D18 is GPIO 18, D5 is GPIO 5, and so on. Firmware uses the GPIO number, for example `pinMode(18, INPUT)`.

The screw-terminal adapter prints the same labels next to its terminals, in the same order. This was checked against a photo of the adapter. Each terminal block has one extra screw at the top with no label. Leave it empty.

Position assumes the adapter is held with the antenna end at the top and USB-C at the bottom. It counts labeled terminals from the top, skipping the unlabeled screw. L4 means the left block, 4th labeled terminal (D34).

| Board label | GPIO (in code) | Position | Connects to | Notes |
|---|---|---|---|---|
| D5 | 5 | R8 | JSN-SR04T Trig | Direct connection. Use a 20 µs trigger pulse (not the HC-SR04's 10 µs). |
| D18 | 18 | R7 | JSN-SR04T Echo | Through a 1 kΩ / 2 kΩ divider (2 kΩ = 2.2 kΩ ∥ 22 kΩ) |
| D27 | 27 | L10 | Rain gauge | 10 kΩ pull-up to 3.3 V. RTC GPIO, so it can wake the board from deep sleep (ext0). |
| D34 | 34 | L4 | Battery divider midpoint | Input-only, ADC1 (works while the radio is on) |
| D35 | 35 | L5 | Solar-sense divider midpoint | Field build only. Input-only, ADC1. 100 kΩ / 100 kΩ from TP4056 IN+. |
| D21 | 21 | R5 | OLED SDA | Status display, bench and field |
| D22 | 22 | R2 | OLED SCL | Status display, bench and field |
| VIN | — | L15 | 5 V rail | USB 5 V comes out here on the bench. In the field the U3V16F5 feeds 5 V in here. |
| 3V3 | — | R15 | 3.3 V rail | Output of the board's regulator |
| GND | — | L14, R14 | Ground | Either GND pin |

The **BOOT** button on the ESP32 (GPIO 0) wakes the node and turns the status display on. It needs no wiring.

The other labels on the board are also GPIOs:
*   VP = GPIO 36 and VN = GPIO 39 (both input-only).
*   TX0/RX0 = GPIO 1/3. These carry USB serial, so leave them free.
*   TX2/RX2 = GPIO 17/16.
*   EN is the reset line, not a GPIO.

## Wiring Guide: Bench Test (USB-Powered, Buildable With Parts in Hand)

Power the ESP32 from your computer over USB-C. Keep it on its screw-terminal adapter beside the breadboard, and run jumper wires from its terminals to the breadboard. On the breadboard, use one pair of edge strips for 5V and GND, and the other pair for 3V3 and GND. Join the two GND strips with a short jumper.

**Breadboard Rails:**
*   5 V rail ← ESP32 **VIN** pin (USB 5 V)
*   3.3 V rail ← ESP32 **3V3** pin
*   GND rail ← ESP32 **GND**

**JSN-SR04T (Water Level):**
*   5V → 5 V rail, GND → GND rail, Trig → **D5**
*   Echo → 1 kΩ → junction → **D18**
*   Junction → 2.2 kΩ → GND, plus a 22 kΩ from the junction to GND (in parallel, together 2.0 kΩ)

**Rain Gauge:** Cut off the RJ11 plug. While tipping the bucket, use a multimeter on continuity to confirm which two conductors are the switch (normally the center pair).
*   Switch wire A → GND
*   Switch wire B → **D27**, plus 10 kΩ from D27 to the 3.3 V rail

**OLED (Status Display):** VCC → 3.3 V rail, GND → GND, SDA → **D21**, SCL → **D22** (I2C address 0x3C). This is the same display that goes in the outdoor box.

**Battery Divider (Bench Stand-In):** 5 V rail → 100 kΩ → junction → **D34**, and junction → 100 kΩ → GND.
*   Before connecting D34, measure the junction with a multimeter. It should read ≈2.4–2.5 V and **must be under 3.3 V**.
*   Firmware should report ≈5.0 V (ADC reading × 2), which validates the ADC math before a battery exists. The display's battery % reads 100, because 5 V is above a full cell.
*   In the field, the top of the divider moves to TP4056 B+.

**D35 (solar sense)** stays unconnected on the USB bench. Set `SOLAR_SENSE_WIRED = false` in the bench code so the firmware doesn't read the floating pin.

## Wiring Guide: Field Power (After "Ordered" Parts Arrive)

**Power Pipeline:**
1.  Solar panel (+) → TP4056 IN+ and Solar panel (−) → TP4056 IN−, using the input solder pads beside the USB-C port (labeled IN+/IN− or +/−). Cut the plug off first. Identify polarity with a multimeter (normally red = +, black = −) and insulate any unused data wires.
2.  TP4056 B+ / B− → parallel 18650 holder
3.  TP4056 OUT+ → U3V16F5 VIN and TP4056 OUT− → U3V16F5 GND
4.  U3V16F5 VOUT → **5 V rail** (ESP32 VIN pin + JSN-SR04T 5V)
5.  All grounds common

**Battery Telemetry:** TP4056 B+ → 100 kΩ → **D34** → 100 kΩ → GND (4.2 V max → 2.1 V at the pin)

**Solar Sense:** TP4056 IN+ → 100 kΩ → **D35** → 100 kΩ → GND (6.0 V max → 3.0 V at the pin). Measure the midpoint in full sun before connecting D35. It must read ≤3.0 V.

Sensor and OLED wiring is identical to the bench test.

**Power Budget (Estimate, Verify on the Bench):**
*   In deep sleep, the dev board's AMS1117 regulator, its power LED, and the JSN-SR04T (~5 mA idle) all stay powered. Expect roughly 15–20 mA from the battery while asleep, not microamps.
*   The OLED is switched off between BOOT presses and draws only microamps. 60 seconds on per press is negligible.
*   The solar-sense divider draws about 25 µA from the panel in sun and nothing from the cells.
*   Two 18650 cells (~5–6 Ah total) give roughly 10–15 days with no sun. The 5 W panel recharges on sunny days.

## Software Requirements

### Outdoor Node (ESP32)
*   **ESP-NOW (`esp_now.h`, `esp_wifi.h`):** Sends readings straight to the CrowPanel on the router's channel, then listens about 300 ms for the CrowPanel's reply. The node never joins Wi-Fi.
*   **ArduinoJSON:** For packing sensor data into a structured payload.
*   **Adafruit_SSD1306 + Adafruit_GFX:** The OLED status display, bench and field.
*   **Preferences (NVS):** Keeps the settings received from the CrowPanel through power loss.
*   **`lib/node_ota`:** Pulls a firmware update from the CrowPanel over ESP-NOW and flashes it with the Arduino `Update` library.

**Wake Cycle:**
*   **Timer:** Every 15 minutes by default (set on the admin page). Reads battery, solar and tank level, sends the report, applies the reply, then sleeps.
*   **Rain gauge tip:** D27 going LOW (`ext0`). Counts the tip and goes straight back to sleep, without readings or radio.
*   **BOOT button (GPIO 0, `ext1`) or power-up:** Sends one report, then shows the OLED status screen for 60 seconds, with new readings every 5 seconds.

**Firmware Notes:**
*   **JSN-SR04T:**
    *   Hold Trig HIGH for 20 µs. Take a median of 5 pings, 60 ms apart.
    *   Readings under 20 cm (blind zone) count as full.
    *   Readings beyond the tank bottom plus 30 cm are stray echoes.
*   **Tank level:**
    *   Full water is **134 cm** (53 in) deep. The sensor face sits a gap above the full-water line, measured at 25–30 cm and set to **27.5 cm** on the admin page.
    *   Water depth = (134 + gap) − distance, and % = depth ÷ 134.
    *   **No echo** counts as 100% only if the last good reading was within 10 cm of the full line. Otherwise the node reports `"level":"error"`, and the CrowPanel keeps the last known level.
*   **Rain Gauge:**
    *   Count each tip in an `RTC_DATA_ATTR` variable.
    *   Wait for the pin to return HIGH before sleeping again, because each closure lasts hundreds of milliseconds.
    *   Tips are cleared only after the CrowPanel acknowledges the report that carried them, so a failed send loses no rain.
    *   0.3 mm per tip by default. Calibrate it on the admin page after pouring a measured volume of water through the gauge.
*   **Battery:**
    *   Take 32 readings of `analogReadMilliVolts(34)`, drop the 8 highest and 8 lowest, average the rest and multiply by 2.
    *   The voltage is then smoothed across wakes. The 100 kΩ divider has no filter capacitor, so single readings are noisy.
    *   Read it first after waking, before the ultrasonic pings and the radio.
*   **Battery %:** Interpolate the 18650 resting-voltage table below. It's an estimate, and it reads high while charging.

    | Volts | 3.00 | 3.45 | 3.68 | 3.74 | 3.77 | 3.79 | 3.82 | 3.87 | 3.92 | 3.98 | 4.06 | 4.20 |
    |---|---|---|---|---|---|---|---|---|---|---|---|---|
    | % | 0 | 5 | 10 | 20 | 30 | 40 | 50 | 60 | 70 | 80 | 90 | 100 |

*   **Charging:** `analogReadMilliVolts(35) * 2` is the panel voltage. The cells count as charging when the panel reads ≥3.8 V **and** is above the battery voltage, and the battery reads <4.15 V. While charging, the TP4056 pulls the panel down to just above the battery (for example 4.03 V panel and 3.93 V battery in sun), so a fixed 4.5 V threshold missed real charging. A dark panel reads about 0.3 V.
*   **Status display:**
    *   **When it shows:** For 60 seconds after the BOOT button is pressed, and after first power-up. Timer and rain wakes leave it off.
    *   **Before deep sleep:** Send `SSD1306_DISPLAYOFF`.
    *   **Layout:**
        *   **Tank:** % in large text, with the distance in cm (or "full") in small text.
        *   **Batt:** % with the voltage in small text. Flashes about once a second while charging.
        *   **WiFi:** `WIFI_SSID` when the CrowPanel acknowledged the last packet, otherwise `None`.
    *   **Use BOOT, not EN:** EN resets the chip and clears the rain count held since the last report.

**Payload (node → CrowPanel, at most 250 bytes):**

```json
{"seq":12,"distance":42.8,"level_pct":89,"level":"ok","battery":64,"batt_v":3.88,"charging":false,
 "solar_v":0.28,"rain":0,"fw":"b4728b85","cv":3}
```

*   **`level`:** `ok`, `full` or `error`.
*   **`rain`:** tips since the last acknowledged report.
*   **`fw`:** the first 8 characters of the firmware's md5.
*   **`cv`:** the settings version the node has applied.
*   **`ota`:** included once after a failed update, for example `"fail:md5"`.

**Reply (CrowPanel → node):**

```json
{"cv":3,"gap":27.5,"int":15,"ch":1}
```

`ch` is the CrowPanel's current Wi-Fi channel. The node switches to it for its next report, because a neighbouring channel still gets through, but more weakly.

When a node update is queued, the reply also carries `"cmd":"update","size":812672,"md5":"<32 hex>"`.

### Indoor Node (CrowPanel ESP32-S3)
*   **GxEPD2:** For driving the e-ink display.
*   **Adafruit_GFX:** For drawing UI elements, shapes, and text.
*   **ESP-NOW:**
    *   The receive callback only replies to the node and queues the packet.
    *   `loop()` does the slow work: SD logging, e-paper redraw and HomeKit updates.
*   **WiFi (Arduino core):** Joins the home 2.4 GHz IoT network, with power saving off.
*   **HomeSpan:**
    *   Publishes the readings to Apple Home, as host `cistern.local` with HomeKit on port 80. It also provides the CrowPanel's OTA server.
    *   `setWifiCredentials()` is required. Without it, HomeSpan never starts HomeKit.
    *   HomeKit has no water-level or rainfall sensor type, so the level is shown as humidity %.
*   **WebServer (port 8080):** The admin page. See below.
*   **microSD:**
    *   Pins: CS 10, SCK 39, MOSI 40, MISO 13. **GPIO 42 HIGH powers the slot.**
    *   Logs `/cistern_history.csv` and stores queued node firmware as `/node.bin`.

## Admin Page (CrowPanel)

Open `http://192.168.194.113:8080/` (the CrowPanel's IP). `http://cistern.local:8080/` works only from the same subnet. Log in as `admin` with `ADMIN_PASS` from the CrowPanel repo's `include/secrets.h`. The page needs no internet access.

*   **Status cards:**
    *   Tank: %, gallons, distance, sensor state.
    *   Battery: %, voltage, solar input, charging.
    *   Outdoor node: last report, reports and missed reports, firmware, settings applied, update status.
    *   CrowPanel: IP, Wi-Fi signal, uptime, memory, microSD space, firmware.
*   **Charts** for 24 h, 7, 30 or 90 days, or all: tank level, water in and out per day (gallons), rain per day (inches), battery voltage. Hover for exact values.
    *   In and out come from level changes. The level is smoothed first, and a change is only counted once it reaches 1%. That filters out sensor noise but still catches slow daily use.
    *   Gallons assume vertical tank walls.
*   **Recent readings and Download CSV:** the last 50 rows, and the whole microSD history as a file.
*   **Settings:**
    *   **Sent to the node with its next report:** sensor gap (cm) and report interval (min).
    *   **Used on the CrowPanel:** tank capacity (gal) and rain gauge mm per tip.
*   **Firmware:** upload new firmware for either board. See [how_to_update_OTA.md](how_to_update_OTA.md).

**CSV columns (`/cistern_history.csv`):**

```
measured_on,water_surface_dist_cm,estimated_gallons,cistern_percentage,battery_percentage,temp_c,rain_tips,level_state,batt_v,solar_v,charging,seq,node_fw
```

*   **`measured_on`:** Unix time (UTC).
*   **`level_state`:** `0` measured, `1` full (blind zone), `2` no echo. On a no-echo row the distance is `-1`, and the percentage and gallons repeat the last known level.
*   **`rain_tips`:** tips since the previous report.
*   **`temp_c`:** always `-127.0`. There's no temperature sensor.

## Firmware Updates

Both boards update over the air. The CrowPanel takes updates over Wi-Fi. The node gets its updates from the CrowPanel over ESP-NOW. Step-by-step instructions are in **[how_to_update_OTA.md](how_to_update_OTA.md)**.

## Setup & Deployment

1.  **Bench Testing (Now, USB-Powered):**
    *   Set the multimeter to continuity and check each terminal you will use (D5, D18, D21, D22, D27, D34, D35, VIN, 3V3, GND) against its pin on the ESP32 itself. Each pair should beep.
    *   Build the bench-test wiring above.
    *   Verify JSN-SR04T distances against a tape measure (targets ≥25 cm away).
    *   Count rain-gauge tips by hand against the firmware count.
    *   Confirm the battery-divider stand-in reads <3.3 V at the junction before connecting D34.
    *   Check the OLED shows Dist, Batt and WiFi.
2.  **Network and ESP-NOW Link:** Follow the Network Setup section above.
    *   Fix the router's 2.4 GHz channel.
    *   Flash the CrowPanel so it joins Wi-Fi, and record the channel and MAC address it prints.
    *   Put the channel and MAC in the outdoor node's `secrets.h`.
    *   Confirm that ESP-NOW packets arrive.
3.  **Power-Stage Bench Test (When Parts Arrive):** Check each item *before* connecting the ESP32:
    *   Holder leads read ≤4.2 V with both cells installed (confirms parallel wiring).
    *   Panel open-circuit voltage in full sun is ≤6.0 V (TP4056 absolute max is 6.5 V).
    *   U3V16F5 output reads 4.8–5.2 V.
    *   Solar-sense midpoint reads ≤3.0 V in full sun.
    *   Then connect the ESP32. Confirm the Batt line flashes in sun and stops when the panel is covered.
    *   Measure deep-sleep current with the multimeter in series with the battery.
4.  **Assembly (One Junction Board):**
    *   The ESP32 stays on its screw-terminal adapter. The TP4056 and U3V16F5 are finished modules, so mount them directly on the enclosure's mounting plate.
    *   One EPLZON board is the junction board. On these boards, holes A–E in each numbered column are connected to each other, and so are holes F–J. Each 5-hole strip works as a small rail. Before soldering, check with continuity mode that two holes in the same strip beep.
    *   Hold the board component side up with column 1 on the left and row J at the top. Solder the resistors flat with their legs 4 holes apart:

        | Part | Holes | Bands (1% metal film) |
        |---|---|---|
        | R1 · 1 kΩ | 1A – 5A | brown black black brown brown |
        | R2a · 2.2 kΩ | 5B – 9B | red red black brown brown |
        | R2b · 22 kΩ | 5C – 9C | red red black red brown |
        | R3 · 10 kΩ | 13A – 17A | brown black black red brown |
        | R4 · 100 kΩ | 1J – 5J | brown black black orange brown |
        | R5 · 100 kΩ | 5I – 9I | brown black black orange brown |
        | R6 · 100 kΩ | 13I – 17I | brown black black orange brown |
        | R7 · 100 kΩ | 9J – 13J | brown black black orange brown |
        | Jumper wire | 9E – 9F | Joins the two GND strips |

    *   Solder the wires:

        | Strip | Hole | Wire to |
        |---|---|---|
        | 5V | 15F | U3V16F5 VOUT |
        | 5V | 15G | ESP32 VIN terminal |
        | 5V | 15H | JSN-SR04T VCC |
        | 3V3 | 17C | ESP32 3V3 terminal |
        | 3V3 | 17B | OLED VCC |
        | GND | 9H | U3V16F5 GND |
        | GND | 9G | ESP32 GND terminal (right block) |
        | GND | 9D | JSN-SR04T GND |
        | GND | 9A | Rain gauge wire A |
        | B+ | 1H | TP4056 B+ (second wire on that pad) |
        | Battery | 5G | ESP32 D34 terminal |
        | Panel | 17J | TP4056 IN+ (second wire on that pad) |
        | Solar | 13G | ESP32 D35 terminal |
        | Echo in | 1C | JSN-SR04T Echo |
        | Echo | 5D | ESP32 D18 terminal |
        | Rain | 13E | Rain gauge wire B |
        | Rain | 13D | ESP32 D27 terminal |

    *   These connections skip the junction board and are wired directly:
        *   JSN-SR04T Trig → ESP32 D5 terminal
        *   OLED SDA → D21 terminal, OLED SCL → D22 terminal, OLED GND → ESP32 GND terminal on the left block (L14)
        *   TP4056 OUT+ → U3V16F5 VIN, and TP4056 OUT− → U3V16F5 GND (ground then reaches the board through the 9H wire)
        *   Solar panel → TP4056 IN+/IN−
        *   Cell holder → TP4056 B+/B−
    *   Use red wire for 5V, orange for 3V3 and black for GND, so the strips are easy to tell apart.
    *   The hole-by-hole drawing is `junction-board-layout.png`.
5.  **Mounting:** Mount the JSN-SR04T transducer at least 25 cm above the highest (overflow) water level, pointing straight down and clear of pipes and walls.
    *   Measure the gap from the sensor face to the full-water line and enter it on the admin page (Settings → sensor gap). At this install it is 25–30 cm.
    *   With water at a known depth, check that the admin page's Tank % matches, and adjust the gap if it doesn't.
6.  **Weatherproofing:**
    *   Drill 1/2" (12.5 mm) holes for three PG7 glands: solar, ultrasonic probe, and rain gauge. The OLED is inside the box and needs no gland.
    *   Mount the ESP32 adapter, junction board, TP4056, U3V16F5 and cell holder on the junction box's mounting plate. Leave the ESP32's BOOT button easy to reach with the lid open.
    *   Mount the OLED facing the clear lid so it can be read without opening the box. Keep it out of direct sun if the box faces south.
    *   Seal all cable gland entries with silicone sealant.
