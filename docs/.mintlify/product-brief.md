# Product brief

## Description
Cistern Water Level Monitor is a two-node ESP32 hardware and firmware system that measures cistern water depth and localized rainfall outdoors using solar power, transmits readings over ESP-NOW, renders a live 7-day trend dashboard on an indoor 5.79" e-ink display, logs historical CSV telemetry to a microSD card, and publishes sensor values to Apple Home via HomeSpan.

## Primary audience
DIY makers and homeowners who want to build, wire, calibrate, flash, or adapt the two-node cistern monitoring system for their own water storage tank and home network.

## Jobs to be done
1. Source the required components and understand the critical electrical protections (JSN-SR04T Echo voltage divider, parallel 18650 wiring, and Pololu U3V16F5 5 V boost regulation).
2. Wire and verify the outdoor ESP32 sensor node on a USB-powered bench test before assembling the solar power stage, EPLZON junction board, and IP67 enclosure.
3. Configure a fixed 2.4 GHz Wi-Fi channel, pair the ESP-NOW link, flash the CrowPanel ESP32-S3 e-ink display firmware with PlatformIO, and connect Apple HomeKit and microSD logging.

## Motivation
Joining Wi-Fi on every wake cycle drains a solar-powered outdoor battery too quickly, and a deep-sleeping ESP32 cannot respond to HomeKit queries. Splitting the system into a low-power ESP-NOW outdoor publisher and an always-on USB-powered indoor e-ink subscriber solves battery autonomy while delivering an at-a-glance wall display, local CSV history, and Apple Home integration.

## Scope notes and assumptions
- Covers the full two-node system documented in `README.md` along with the CrowPanel indoor firmware in `src/main.cpp` and `platformio.ini`.
- The outdoor ESP32 firmware lives in a separate repository; these docs cover its hardware wiring, pin map, power pipeline, firmware requirements, and ESP-NOW JSON payload contract expected by the indoor node.
- Hardcoded Wi-Fi credentials currently present in `src/main.cpp` are omitted from the documentation in favor of placeholder values and an untracked `include/secrets.h` pattern.
