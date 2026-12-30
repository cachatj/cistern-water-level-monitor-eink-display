// State shared between the ESP-NOW link, the e-paper dashboard and the admin web server.
#pragma once
#include <Arduino.h>

// Settings edited on the admin page and kept in NVS ("cistern" namespace).
// gap and interval are sent to the outdoor node; capacity and mm/tip are
// used only here, to turn readings into gallons and inches.
struct Settings {
  float gapCm;           // sensor face to full-water line
  uint16_t intervalMin;  // node report interval
  uint32_t capacityGal;  // tank volume when full
  float mmPerTip;        // rain gauge calibration
  uint32_t configVer;    // bumped on every change; the node echoes it back as "cv"
  // Pending node firmware (stored on SD as /node.bin)
  char pendingMd5[33];   // empty when no update is queued
  uint32_t pendingSize;
  uint8_t pendingAttempts;
  char lastOtaResult[48];
};

// Last report from the outdoor node, kept in RAM for the status page.
struct NodeStatus {
  bool seen;
  uint8_t mac[6];
  uint32_t lastSeenEpoch;
  uint32_t packets;
  uint32_t missed;       // gaps in the seq counter
  int32_t lastSeq;
  char fw[9];
  uint32_t cv;
  char lastJson[251];
};

// Cached 7-day weather forecast from Open-Meteo (ZIP 45778, Stewart OH).
struct WeatherForecast {
  bool valid;
  uint32_t updatedEpoch;
  int16_t wmo[7];        // WMO weather codes for today..+6d (-1 if unset)
  uint8_t icons[7];      // 0=sun, 1=cloudy, 2=rain, 3=partly-cloudy, 4=snow
  char dates[7][11];     // "YYYY-MM-DD"
};

extern Settings settings;
extern NodeStatus nodeStatus;
extern WeatherForecast weatherForecast;

void settingsLoad();
void settingsSave();
// Rebuild the ESP-NOW reply the node gets after each report. Call after any
// change to settings or the pending firmware.
void rebuildReply();
// Copy the current reply into buf (thread-safe; called from the Wi-Fi task).
// withUpdate=false gives the same reply without the firmware-update command.
size_t copyReply(char *buf, size_t cap, bool withUpdate);
