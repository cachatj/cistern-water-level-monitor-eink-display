#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include "secrets.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <lwip/netif.h>
#include <lwip/tcpip.h>
#include <esp_now.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <FS.h>
#include <HomeSpan.h>
#include "cistern_shared.h"
#include "admin_web.h"

// ============================================================================
// Pin maps — defaults match the CrowPanel 5.79" ESP32-S3 E-Paper board.
// ============================================================================
// Display SPI Pins
#define EPD_CS 45
#define EPD_DC 46
#define EPD_RST 47
#define EPD_BUSY 48
#define EPD_SCK 12
#define EPD_MOSI 11
#define EPD_PWR 7

// microSD SPI Pins (Independent HSPI bus), per the Elecrow wiki and factory firmware
#define SD_CS 10
#define SD_SCK 39
#define SD_MOSI 40
#define SD_MISO 13
#define SD_PWR 42   // HIGH powers the microSD slot

// Driver class for the 5.79" / 272 x 792 B/W panel.
GxEPD2_BW<GxEPD2_579_GDEY0579T93, GxEPD2_579_GDEY0579T93::HEIGHT> display(
    GxEPD2_579_GDEY0579T93(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));

// Initialize independent SPI bus for the microSD Card
SPIClass sdSPI(HSPI);

// ============================================================================
// State structures
// ============================================================================
struct DashboardState
{
  int currentGallons;
  int capacityGallons;
  int percentage;
  int dailyUse;
  int daysRemaining;
  float change12h;
  float sensorDistanceCm;
  int batteryLevel;
  String status;         // "RISING" / "FALLING" / "STABLE"
  String updatedAt;      // pre-formatted clock time (e.g., "10:42 AM")
  int trend[7];          // 0-100, oldest -> newest (past 7 days)
  int rain[7];           // rainfall in hundredths of an inch (in * 100, past 7 days)
  uint8_t weather[7];    // 7-day forecast (today..+6d): 0=sun, 1=cloudy, 2=rain, 3=partly-cloudy, 4=snow
  uint8_t levelState;    // 0=measured, 1=full (water in the sensor's blind zone), 2=sensor error
};

// Global dashboard state (initialized with placeholders, updated in real-time)
DashboardState currentState = {
    /* current        */ 0,
    /* capacity       */ 1600, // Calibrated capacity
    /* percent        */ 0,
    /* dailyUse       */ 45,   // Estimated average daily use
    /* daysRemaining  */ 0,
    /* change12h      */ 0.0f,
    /* sensorDistance */ -1.0f,  // no reading yet
    /* battery        */ 100,
    /* status         */ "STABLE",
    /* updatedAt      */ "Waiting...",
    /* trend          */ {0, 0, 0, 0, 0, 0, 0},
    /* rain           */ {0, 0, 0, 0, 0, 0, 0},
    /* weather        */ {0, 0, 0, 0, 0, 0, 0}, // Sun defaults
    /* levelState     */ 2,      // no reading yet
};

// C++ Struct matching the specified microSD CSV schema
struct DataRecord {
  uint32_t measured_on;          // UNIX Epoch timestamp
  float water_surface_dist_cm;   // raw distance
  uint32_t estimated_gallons;    // whole gallons
  uint8_t cistern_percentage;    // whole percentage
  uint8_t battery_percentage;    // whole battery percentage
  float temp_c;                  // temperature
  uint16_t rain_tips;            // tips since the node's previous report
  uint8_t level_state;           // 0=measured, 1=full (blind zone), 2=no echo
  float batt_v;
  float solar_v;
  bool charging;
  int32_t seq;
  char node_fw[9];
  float dist_min_cm;             // -1 when unavailable (legacy fw or no echo)
  float dist_max_cm;             // -1 when unavailable
  int8_t pings_good;             // -1 when unavailable
};

// ============================================================================
// HomeSpan HomeKit characteristics pointers
// ============================================================================
SpanCharacteristic *hkPercentageSensor = nullptr;
SpanCharacteristic *hkTempSensor = nullptr;
SpanCharacteristic *hkBatteryLevel = nullptr;
SpanCharacteristic *hkLowBattery = nullptr;
SpanCharacteristic *hkChargingState = nullptr;

struct CisternHomeKitDevice : SpanAccessory {
  CisternHomeKitDevice() : SpanAccessory() {
    new Service::AccessoryInformation();
    new Characteristic::Identify();
    new Characteristic::Manufacturer("DIY");
    new Characteristic::Model("ESP32 Cistern Monitor");
    new Characteristic::SerialNumber("CISTERN-01");
    new Characteristic::Name("Cistern Monitor");
    
    // We expose water level percentage (0-100%) as a Relative Humidity sensor
    new Service::HumiditySensor();
    hkPercentageSensor = new Characteristic::CurrentRelativeHumidity(0);
    new Characteristic::Name("Water Level");
    
    // Cistern temperature sensor (DS18B20 telemetry)
    new Service::TemperatureSensor();
    hkTempSensor = new Characteristic::CurrentTemperature(0.0);
    new Characteristic::Name("Cistern Temperature");
    
    // Battery Status
    new Service::BatteryService();
    hkBatteryLevel = new Characteristic::BatteryLevel(100);
    hkChargingState = new Characteristic::ChargingState(0); // 0 = not charging, 1 = charging (solar)
    hkLowBattery = new Characteristic::StatusLowBattery(0); // 0 = normal, 1 = low
  }
};

// ============================================================================
// microSD Logging & History Management
// ============================================================================
static const char *CSV_HEADER =
    "measured_on,water_surface_dist_cm,estimated_gallons,cistern_percentage,battery_percentage,temp_c,rain_tips,"
    "level_state,batt_v,solar_v,charging,seq,node_fw,d_min,d_max,n_good";
static const int CSV_EXPECTED_COMMAS = 15;  // 16 columns

// Make sure the history file has the latest header row and column count.
// Historical rows written under an older schema are padded with empty (null)
// trailing fields so every row has the same number of columns.
void ensureCsvHeader() {
  if (SD.exists(HISTORY_CSV_PATH)) {
    File f = SD.open(HISTORY_CSV_PATH, FILE_READ);
    String firstLine;
    if (f) {
      firstLine = f.readStringUntil('\n');
      firstLine.trim();
      f.close();
    }
    if (firstLine == CSV_HEADER) return;

    // Migrate in-place via /history.tmp; restore original if open fails.
    SD.remove("/history.tmp");
    if (!SD.rename(HISTORY_CSV_PATH, "/history.tmp")) {
      Serial.println("CRITICAL: Failed to rename history CSV for migration!");
      return;
    }
    File in = SD.open("/history.tmp", FILE_READ);
    File out = SD.open(HISTORY_CSV_PATH, FILE_WRITE);
    if (!in || !out) {
      if (in) in.close();
      if (out) out.close();
      SD.remove(HISTORY_CSV_PATH);
      SD.rename("/history.tmp", HISTORY_CSV_PATH);
      Serial.println("CRITICAL: Failed to open files during history CSV migration!");
      return;
    }
    out.println(CSV_HEADER);
    uint32_t migrated = 0;
    while (in.available()) {
      String line = in.readStringUntil('\n');
      while (line.endsWith("\r") || line.endsWith("\n")) line.remove(line.length() - 1);
      if (line.length() == 0) continue;
      if (line.startsWith("measured_on,")) continue;  // skip previous header
      int commas = 0;
      for (size_t i = 0; i < line.length(); i++) {
        if (line[i] == ',') commas++;
      }
      out.print(line);
      while (commas < CSV_EXPECTED_COMMAS) {
        out.print(',');
        commas++;
      }
      out.print('\n');
      migrated++;
    }
    out.close();
    in.close();
    SD.remove("/history.tmp");
    Serial.printf("Migrated history CSV to 16 columns (%lu historical rows padded).\n", (unsigned long)migrated);
    return;
  }
  File out = SD.open(HISTORY_CSV_PATH, FILE_WRITE);
  if (out) {
    out.println(CSV_HEADER);
    out.close();
  }
}

void logDataToSD(const DataRecord &record) {
  ensureCsvHeader();
  File file = SD.open(HISTORY_CSV_PATH, FILE_APPEND);
  if (file) {
    file.print(record.measured_on);
    file.print(",");
    file.print(record.water_surface_dist_cm, 1);
    file.print(",");
    file.print(record.estimated_gallons);
    file.print(",");
    file.print(record.cistern_percentage);
    file.print(",");
    file.print(record.battery_percentage);
    file.print(",");
    file.print(record.temp_c, 1);
    file.print(",");
    file.print(record.rain_tips);
    file.print(",");
    file.print(record.level_state);
    file.print(",");
    file.print(record.batt_v, 2);
    file.print(",");
    file.print(record.solar_v, 2);
    file.print(",");
    file.print(record.charging ? 1 : 0);
    file.print(",");
    file.print(record.seq);
    file.print(",");
    file.print(record.node_fw);
    file.print(",");
    if (record.pings_good > 0 && record.dist_min_cm >= 0.0f) file.print(record.dist_min_cm, 1);
    file.print(",");
    if (record.pings_good > 0 && record.dist_max_cm >= 0.0f) file.print(record.dist_max_cm, 1);
    file.print(",");
    if (record.pings_good >= 0) file.print((int)record.pings_good);
    file.println();
    file.close();
    Serial.println("Data successfully written to microSD CSV.");
  } else {
    Serial.println("CRITICAL: Failed to write data to microSD card!");
  }
}

// Parses the CSV file to load the last 7 days of midnight aggregates
void loadTrendDataFromSD() {
  File file = SD.open(HISTORY_CSV_PATH, FILE_READ);
  if (!file) {
    Serial.println("No history file found on microSD, keeping placeholders.");
    return;
  }
  
  // Calculate midnight offsets for the last 7 days
  time_t nowTime = time(nullptr);
  struct tm nowInfo;
  if (!localtime_r(&nowTime, &nowInfo)) {
    Serial.println("Unable to fetch local time for trend logic.");
    file.close();
    return;
  }
  
  struct tm tempTm = nowInfo;
  tempTm.tm_hour = 0;
  tempTm.tm_min = 0;
  tempTm.tm_sec = 0;
  time_t todayMidnight = mktime(&tempTm);
  
  time_t midnights[7];
  for (int i = 0; i < 7; i++) {
    midnights[i] = todayMidnight - (6 - i) * 24 * 3600;
  }
  
  // Skip the CSV header line
  if (file.available()) {
    file.readStringUntil('\n');
  }
  
  int latestPercent[7] = {0};
  float dailyRainTips[7] = {0.0f};
  bool dayHasData[7] = {false};
  
  while (file.available()) {
    String line = file.readStringUntil('\n');
    if (line.length() == 0) continue;
    
    uint32_t timestamp = 0;
    float dist = 0.0f;
    uint32_t gallons = 0;
    int percent = 0;
    int battery = 0;
    float temp = 0.0f;
    int tips = 0;
    
    // Parse the row
    int parsed = sscanf(line.c_str(), "%u,%f,%u,%d,%d,%f,%d", &timestamp, &dist, &gallons, &percent, &battery, &temp, &tips);
    if (parsed >= 7) {
      for (int i = 0; i < 7; i++) {
        time_t dayStart = midnights[i];
        time_t dayEnd = dayStart + 24 * 3600;
        if (timestamp >= dayStart && timestamp < dayEnd) {
          latestPercent[i] = percent;
          dailyRainTips[i] += tips;
          dayHasData[i] = true;
          break;
        }
      }
    }
  }
  file.close();
  
  // Populate our dashboard arrays (zero first so cleared history doesn't linger)
  for (int i = 0; i < 7; i++) {
    currentState.trend[i] = 0;
    currentState.rain[i] = 0;
    if (dayHasData[i]) {
      currentState.trend[i] = latestPercent[i];
      // Store rainfall in hundredths of an inch (mm per tip is set on the admin page)
      const float INCHES_PER_TIP = settings.mmPerTip / 25.4f;
      float rainIn = dailyRainTips[i] * INCHES_PER_TIP;
      currentState.rain[i] = (int)lroundf(rainIn * 100.0f);
    }
  }
  Serial.println("Trend data reloaded successfully.");
}

void drawDashboard(const DashboardState &s);

void clearHistoryCsv() {
  SD.remove(HISTORY_CSV_PATH);
  ensureCsvHeader();
  for (int i = 0; i < 7; i++) {
    currentState.trend[i] = 0;
    currentState.rain[i] = 0;
  }
  drawDashboard(currentState);
  display.hibernate();
  Serial.println("History CSV cleared to 0 rows.");
}

// ============================================================================
// 7-Day Weather Forecast (Open-Meteo; exact coords in gitignored secrets.h)
// ============================================================================
#ifndef WEATHER_LAT
#define WEATHER_LAT "39.335"
#endif
#ifndef WEATHER_LON
#define WEATHER_LON "-81.895"
#endif
static const char *WEATHER_URL =
    "http://api.open-meteo.com/v1/forecast?latitude=" WEATHER_LAT "&longitude=" WEATHER_LON
    "&daily=weather_code&timezone=America%2FNew_York&forecast_days=7";
static const unsigned long WEATHER_REFRESH_MS = 3UL * 60UL * 60UL * 1000UL;  // 3 hours
static const unsigned long WEATHER_RETRY_MS   = 5UL * 60UL * 1000UL;         // 5 min on failure
static unsigned long lastWeatherAttemptMs = 0;
static bool ntpStarted = false;
static bool ntpSynced  = false;
static const uint16_t WIFI_MTU_LIMIT = 640;   // <=640 B frames pass cleanly at -78 dBm and across subnets

// Clamp active lwIP netif MTU so outbound TCP segments (/, /data.csv) stay <= 1400 B.
static void clampWifiMtu() {
  LOCK_TCPIP_CORE();
  for (struct netif *n = netif_list; n != nullptr; n = n->next) {
    if (n->mtu > WIFI_MTU_LIMIT) {
      n->mtu = WIFI_MTU_LIMIT;
    }
  }
  UNLOCK_TCPIP_CORE();
}

static void ensureNtpStarted() {
  if (ntpStarted || WiFi.status() != WL_CONNECTED) return;
  configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov", "time.google.com");
  ntpStarted = true;
  Serial.println("NTP sync started.");
}

// Map WMO weather interpretation code -> icon id:
// 0=sun, 1=cloudy, 2=rain, 3=partly-cloudy, 4=snow
static uint8_t wmoToIcon(int code) {
  if (code <= 1) return 0;                                          // Clear / mainly clear
  if (code == 2) return 3;                                          // Partly cloudy
  if (code == 3 || code == 45 || code == 48) return 1;              // Overcast / fog
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 4; // Snow / snow showers
  return 2;                                                         // Drizzle, rain, showers, thunderstorm
}

// Returns Mon=0 .. Sun=6 from "YYYY-MM-DD", or -1 on parse failure.
static int dayOfWeekFromIso(const char *iso) {
  int y = 0, m = 0, d = 0;
  if (sscanf(iso, "%d-%d-%d", &y, &m, &d) != 3) return -1;
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  int sun0 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
  return (sun0 + 6) % 7;  // convert Sun=0..Sat=6 -> Mon=0..Sun=6
}

// Fetch 7-day forecast for 45778. Returns true if icons/dates updated.
static bool fetchWeatherForecast() {
  lastWeatherAttemptMs = millis();
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(3000);
  if (!http.begin(WEATHER_URL)) return false;

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("Weather fetch failed: HTTP %d\n", code);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    Serial.printf("Weather JSON error: %s\n", err.c_str());
    return false;
  }

  JsonArray codes = doc["daily"]["weather_code"].as<JsonArray>();
  JsonArray times = doc["daily"]["time"].as<JsonArray>();
  if (codes.size() < 7 || times.size() < 7) {
    Serial.println("Weather JSON missing 7-day daily arrays.");
    return false;
  }

  bool changed = !weatherForecast.valid;
  for (int i = 0; i < 7; i++) {
    int16_t wmo = codes[i] | 0;
    uint8_t icon = wmoToIcon(wmo);
    const char *iso = times[i] | "";
    if (weatherForecast.icons[i] != icon || strncmp(weatherForecast.dates[i], iso, 10) != 0) {
      changed = true;
    }
    weatherForecast.wmo[i] = wmo;
    weatherForecast.icons[i] = icon;
    strlcpy(weatherForecast.dates[i], iso, sizeof(weatherForecast.dates[i]));
    currentState.weather[i] = icon;
  }
  weatherForecast.valid = true;
  weatherForecast.updatedEpoch = (uint32_t)time(nullptr);
  Serial.printf("Weather updated (45778): [%d,%d,%d,%d,%d,%d,%d]\n",
                weatherForecast.wmo[0], weatherForecast.wmo[1], weatherForecast.wmo[2],
                weatherForecast.wmo[3], weatherForecast.wmo[4], weatherForecast.wmo[5],
                weatherForecast.wmo[6]);
  return changed;
}

// ============================================================================
// Drawing helpers
// ============================================================================
static void drawCenteredText(const char *s, int16_t x0, int16_t x1, int16_t y)
{
  int16_t bx, by;
  uint16_t bw, bh;
  display.getTextBounds(s, 0, 0, &bx, &by, &bw, &bh);
  int16_t cx = x0 + (x1 - x0 - (int16_t)bw) / 2 - bx;
  display.setCursor(cx, y);
  display.print(s);
}

static void drawSun(int cx, int cy)
{
  display.fillCircle(cx, cy, 4, GxEPD_BLACK);
  for (int k = 0; k < 8; k++)
  {
    float a = k * (PI / 4.0f);
    int x1 = cx + (int)lroundf(7.0f * cosf(a));
    int y1 = cy + (int)lroundf(7.0f * sinf(a));
    int x2 = cx + (int)lroundf(10.0f * cosf(a));
    int y2 = cy + (int)lroundf(10.0f * sinf(a));
    display.drawLine(x1, y1, x2, y2, GxEPD_BLACK);
  }
}

static void drawCloudOutline(int cx, int cy)
{
  display.fillCircle(cx - 6, cy + 1, 5, GxEPD_BLACK);
  display.fillCircle(cx + 1, cy - 3, 7, GxEPD_BLACK);
  display.fillCircle(cx + 8, cy + 1, 5, GxEPD_BLACK);
  display.fillRoundRect(cx - 11, cy + 1, 24, 6, 3, GxEPD_BLACK);

  display.fillCircle(cx - 6, cy + 1, 3, GxEPD_WHITE);
  display.fillCircle(cx + 1, cy - 3, 5, GxEPD_WHITE);
  display.fillCircle(cx + 8, cy + 1, 3, GxEPD_WHITE);
  display.fillRect(cx - 7, cy + 1, 16, 4, GxEPD_WHITE);
}

static void drawCloudFilled(int cx, int cy)
{
  display.fillCircle(cx - 6, cy + 1, 5, GxEPD_BLACK);
  display.fillCircle(cx + 1, cy - 3, 7, GxEPD_BLACK);
  display.fillCircle(cx + 8, cy + 1, 5, GxEPD_BLACK);
  display.fillRoundRect(cx - 11, cy + 1, 24, 6, 3, GxEPD_BLACK);
}

static void drawRainCloud(int cx, int cy)
{
  drawCloudFilled(cx, cy - 2);
  for (int i = -1; i <= 1; i++)
  {
    int rx = cx + i * 5;
    display.drawLine(rx, cy + 7, rx - 2, cy + 12, GxEPD_BLACK);
    display.drawLine(rx + 1, cy + 7, rx - 1, cy + 12, GxEPD_BLACK);
  }
}

static void drawSnowCloud(int cx, int cy)
{
  drawCloudOutline(cx, cy - 2);
  const int sx[3] = {cx - 6, cx, cx + 6};
  const int sy[3] = {cy + 9, cy + 11, cy + 9};
  for (int i = 0; i < 3; i++)
  {
    display.drawLine(sx[i] - 2, sy[i], sx[i] + 2, sy[i], GxEPD_BLACK);
    display.drawLine(sx[i], sy[i] - 2, sx[i], sy[i] + 2, GxEPD_BLACK);
  }
}

static void drawWeatherIcon(uint8_t code, int cx, int cy)
{
  switch (code)
  {
  case 0:
    drawSun(cx, cy);
    break;
  case 1:
    drawCloudOutline(cx, cy);
    break;
  case 2:
    drawRainCloud(cx, cy);
    break;
  case 3:
    drawSun(cx - 5, cy - 3);
    drawCloudOutline(cx + 3, cy + 3);
    break;
  case 4:
    drawSnowCloud(cx, cy);
    break;
  }
}

// ============================================================================
// drawDashboard — Renders E-Ink layout based on currentState
// ============================================================================
void drawDashboard(const DashboardState &s)
{
  display.setFullWindow();
  display.firstPage();
  do
  {
    display.fillScreen(GxEPD_WHITE);
    display.setTextColor(GxEPD_BLACK);

    // ---------- LEFT PANEL: Tank Shape (x = 0 .. 252) ----------
    const int tankX = 52, tankY = 22;
    const int tankW = 132, tankH = 224;

    // Rounded fitting caps on top/bottom
    display.fillRoundRect(tankX + tankW / 2 - 12, tankY - 8, 24, 9, 3, GxEPD_BLACK);
    display.fillRoundRect(tankX + tankW / 2 - 12, tankY + tankH - 1, 24, 9, 3, GxEPD_BLACK);

    // Outer tank rounded borders (2 px)
    display.drawRoundRect(tankX, tankY, tankW, tankH, 16, GxEPD_BLACK);
    display.drawRoundRect(tankX + 1, tankY + 1, tankW - 2, tankH - 2, 15, GxEPD_BLACK);

    // Water level fill with rounded bottom corners hugging the inner tank
    const int innerH = tankH - 8;
    const int fillH = (s.percentage * innerH) / 100;
    const int waterY = tankY + tankH - 4 - fillH;
    if (fillH > 0)
    {
      if (fillH >= 22)
      {
        display.fillRoundRect(tankX + 4, waterY, tankW - 8, fillH, 11, GxEPD_BLACK);
        if (s.percentage < 98)
        {
          display.fillRect(tankX + 4, waterY, tankW - 8, 12, GxEPD_BLACK);
        }
      }
      else
      {
        display.fillRoundRect(tankX + 4, waterY, tankW - 8, fillH, fillH / 2, GxEPD_BLACK);
      }
    }

    // Percentage tick marks
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(GxEPD_BLACK);
    const int tickX = tankX + tankW + 8;
    for (int i = 0; i <= 4; i++)
    {
      int ty = tankY + tankH - (i * tankH / 4);
      display.drawLine(tickX, ty, tickX + 8, ty, GxEPD_BLACK);
      char buf[6];
      snprintf(buf, sizeof(buf), "%d", i * 25);
      display.setCursor(tickX + 12, ty + 5);
      display.print(buf);
    }

    // Centered percentage number (inverts color if covered by water)
    const int numberCenterY = tankY + tankH / 2 + 8;
    const uint16_t numColor = (numberCenterY >= waterY) ? GxEPD_WHITE : GxEPD_BLACK;
    display.setTextColor(numColor);
    display.setFont(&FreeSansBold24pt7b);
    char pct[4];
    snprintf(pct, sizeof(pct), "%d", s.percentage);
    drawCenteredText(pct, tankX, tankX + tankW, numberCenterY);

    display.setFont(&FreeSans9pt7b);
    drawCenteredText("PERCENT", tankX, tankX + tankW, numberCenterY + 24);
    display.setTextColor(GxEPD_BLACK);

    // ---------- DIVIDER ----------
    display.drawLine(254, 14, 254, 258, GxEPD_BLACK);

    // ---------- CENTER COLUMN: Stats Block (x = 266 .. 468) ----------
    const int cX = 268;
    int y = 24;

    display.setFont(&FreeSans9pt7b);
    display.setCursor(cX, y);
    display.print("STATUS");

    y = 50;
    // Status triangle indicator
    if (s.status == "RISING") {
      display.fillTriangle(cX, y, cX + 14, y, cX + 7, y - 14, GxEPD_BLACK);
    } else if (s.status == "FALLING") {
      display.fillTriangle(cX, y - 14, cX + 14, y - 14, cX + 7, y, GxEPD_BLACK);
    } else {
      display.fillRoundRect(cX, y - 9, 14, 4, 2, GxEPD_BLACK);
    }

    display.setFont(&FreeSansBold12pt7b);
    display.setCursor(cX + 22, y);
    display.print(s.status);

    y = 70;
    display.setFont(&FreeSans9pt7b);
    display.setCursor(cX, y);
    display.print(s.change12h >= 0 ? "+" : "");
    display.print(s.change12h, 1);
    display.print("% last 12h");

    y = 78;
    display.drawLine(cX, y, cX + 190, y, GxEPD_BLACK);

    auto block = [&](int labelY, int valueY, const char *label, const String &value, bool bold)
    {
      display.setFont(&FreeSans9pt7b);
      display.setCursor(cX, labelY);
      display.print(label);
      display.setFont(bold ? &FreeSansBold12pt7b : &FreeSans12pt7b);
      display.setCursor(cX, valueY);
      display.print(value);
    };

    block(100, 121, "CURRENT",        String(s.currentGallons) + " gal",  false);
    block(148, 169, "DAILY USE",      "~" + String(s.dailyUse) + " gal/day", false);
    block(196, 219, "DAYS REMAINING", s.daysRemaining > 0 ? "~" + String(s.daysRemaining) + " days" : "Empty", true);

    // ---------- DIVIDER ----------
    display.drawLine(474, 14, 474, 258, GxEPD_BLACK);

    // ---------- RIGHT PANEL: 7-Day Forecast + Past 7-Day Chart (x = 486 .. 784) ----------
    const int rX0 = 486, rX1 = 784;
    const int rW = rX1 - rX0;

    // 7-day forecast strip (Today -> +6 days for 45778)
    const char *days[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};

    time_t nowTime = time(nullptr);
    struct tm nowInfo;
    int currentDayOfWeek = 0; // Mon=0, Sun=6
    if (localtime_r(&nowTime, &nowInfo)) {
      currentDayOfWeek = (nowInfo.tm_wday + 6) % 7;
    }

    for (int i = 0; i < 7; i++)
    {
      int slotW = rW / 7;
      int ix = rX0 + i * slotW + slotW / 2;
      drawWeatherIcon(s.weather[i], ix, 22);
      display.setFont(&FreeSans9pt7b);
      int16_t bx, by;
      uint16_t bw, bh;

      int dayIndex = (weatherForecast.valid && weatherForecast.dates[i][0])
                         ? dayOfWeekFromIso(weatherForecast.dates[i])
                         : -1;
      if (dayIndex < 0) dayIndex = (currentDayOfWeek + i) % 7;
      display.getTextBounds(days[dayIndex], 0, 0, &bx, &by, &bw, &bh);
      display.setCursor(ix - bw / 2 - bx, 54);
      display.print(days[dayIndex]);
      if (i == 0) {
        // Subtle underline marks Today (leftmost forecast slot)
        display.fillRect(ix - bw / 2, 57, bw, 2, GxEPD_BLACK);
      }
    }

    // Thin divider separating upcoming 7-day forecast from past 7-day chart
    display.drawLine(rX0, 62, rX1, 62, GxEPD_BLACK);

    // Chart frame
    const int gX0 = rX0 + 30;
    const int gX1 = rX1 - 6;
    const int gY0 = 72;
    const int gY1 = 212;
    const int gH = gY1 - gY0;

    // Y-Axis tick dots
    display.setFont(&FreeSans9pt7b);
    for (int i = 0; i <= 4; i++)
    {
      int gy = gY1 - (i * gH / 4);
      for (int dx = gX0; dx <= gX1; dx += 4)
        display.drawPixel(dx, gy, GxEPD_BLACK);
      char buf[6];
      snprintf(buf, sizeof(buf), "%d", i * 25);
      display.setCursor(rX0, gy + 5);
      display.print(buf);
    }

    // Rain Bars (clean rounded bars behind the line chart)
    int maxRain = 1;
    for (int i = 0; i < 7; i++)
      if (s.rain[i] > maxRain)
        maxRain = s.rain[i];
    const int barW = 18;
    for (int i = 0; i < 7; i++)
    {
      if (s.rain[i] <= 0)
        continue;
      int bxC = gX0 + i * (gX1 - gX0) / 6;
      int bh = (s.rain[i] * gH) / (maxRain * 2);
      if (bh < 6) bh = 6;
      int bx0 = bxC - barW / 2;
      display.drawRoundRect(bx0, gY1 - bh, barW, bh, 4, GxEPD_BLACK);
      display.drawRoundRect(bx0 + 1, gY1 - bh + 1, barW - 2, bh - 2, 3, GxEPD_BLACK);
    }

    // Water level trend lines with rounded node markers
    auto pt = [&](int i, int v, int &px, int &py)
    {
      px = gX0 + i * (gX1 - gX0) / 6;
      py = gY1 - (v * gH) / 100;
    };
    for (int i = 0; i < 6; i++)
    {
      int x1, y1, x2, y2;
      pt(i, s.trend[i], x1, y1);
      pt(i + 1, s.trend[i + 1], x2, y2);
      display.drawLine(x1, y1, x2, y2, GxEPD_BLACK);
      display.drawLine(x1, y1 + 1, x2, y2 + 1, GxEPD_BLACK);
    }
    for (int i = 0; i < 7; i++)
    {
      int px, py;
      pt(i, s.trend[i], px, py);
      display.fillCircle(px, py, 3, GxEPD_BLACK);
    }

    display.setFont(&FreeSans9pt7b);
    drawCenteredText("Past 7d Level & Rain (in)", rX0, rX1, gY1 + 19);

    // ---------- FOOTER DATA ----------
    // Center Column Footer
    display.setFont(&FreeSans9pt7b);
    display.setCursor(cX, 249);
    display.print("SENSOR: ");
    if (s.levelState == 1) {
      display.print("full");
    } else if (s.levelState == 2) {
      display.print("no echo");
    } else {
      display.print(s.sensorDistanceCm, 1);
      display.print("cm");
    }

    display.setCursor(cX, 266);
    display.print("UPDATED: ");
    display.print(s.updatedAt);

    // Right Column Footer (wide gap between Batt and ESP32 status)
    display.setCursor(rX0, 266);
    display.print("Batt: ");
    display.print(s.batteryLevel);
    display.print("%");

    const char *espLabel = "ESP32 LINKED";
    int16_t bx, by;
    uint16_t bw, bh;
    display.getTextBounds(espLabel, 0, 0, &bx, &by, &bw, &bh);
    int espX = rX1 - bw - bx;
    display.fillCircle(espX - 9, 261, 3, GxEPD_BLACK);
    display.setCursor(espX, 266);
    display.print(espLabel);

  } while (display.nextPage());
}

// ============================================================================
// ESP-NOW Receive Callback
// ============================================================================
// The Wi-Fi task runs this callback, so it only does quick work: reply to the
// node right away (it listens for ~300 ms after its ACK), then hand the packet
// to loop(), which does the slow SD, e-paper and HomeKit work.
struct IncomingPacket {
  uint8_t mac[6];
  char json[251];
};
static QueueHandle_t packetQueue = nullptr;

// Node firmware chunks: the node sends 'R' + uint32 offset, loop() answers
// 'C' + offset + up to 240 bytes read from /node.bin on the microSD.
struct ChunkRequest {
  uint8_t mac[6];
  uint32_t offset;
};
static QueueHandle_t chunkQueue = nullptr;
static File otaFile;
static unsigned long otaLastRequest = 0;
static volatile unsigned long otaOfferAt = 0;

static void addPeerIfNeeded(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return;
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = 0;  // current channel
  peer.encrypt = false;
  esp_now_add_peer(&peer);
}

void serveChunk(const ChunkRequest &req) {
  otaLastRequest = millis();
  if (!settings.pendingMd5[0]) {
    uint8_t e = 'E';
    esp_now_send(req.mac, &e, 1);
    return;
  }
  if (!otaFile) {
    otaFile = SD.open(NODE_BIN_PATH, FILE_READ);
    if (!otaFile) return;  // the node times out and reports the failure
    Serial.println("Node update: transfer started");
  }
  uint8_t pkt[5 + 240];
  pkt[0] = 'C';
  memcpy(pkt + 1, &req.offset, 4);
  if (!otaFile.seek(req.offset)) return;
  int n = otaFile.read(pkt + 5, 240);
  if (n <= 0) return;
  esp_now_send(req.mac, pkt, 5 + n);
  if (req.offset + n >= otaFile.size()) Serial.println("Node update: last chunk sent");
}

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len) {
  const uint8_t *mac_addr = recv_info->src_addr;
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
#endif
  if (len <= 0 || len > 250) return;
  if (data[0] == 'R' && len == 5) {  // firmware chunk request
    ChunkRequest req;
    memcpy(req.mac, mac_addr, 6);
    memcpy(&req.offset, data + 1, 4);
    if (chunkQueue) xQueueSend(chunkQueue, &req, 0);
    return;
  }
  if (data[0] != '{') return;
  IncomingPacket pkt;
  memcpy(pkt.mac, mac_addr, 6);
  memcpy(pkt.json, data, len);
  pkt.json[len] = '\0';

  // Leave out the update command if this report shows the update already
  // landed, or if it's the last allowed failure.
  bool withUpdate = settings.pendingMd5[0] != '\0';
  if (withUpdate) {
    JsonDocument doc;
    if (!deserializeJson(doc, pkt.json)) {
      const char *fw = doc["fw"] | "";
      const char *ota = doc["ota"] | "";
      if (strlen(fw) == 8 && strncmp(fw, settings.pendingMd5, 8) == 0) withUpdate = false;
      if (strncmp(ota, "fail", 4) == 0 && settings.pendingAttempts + 1 >= 3) withUpdate = false;
    }
  }

  addPeerIfNeeded(mac_addr);
  char reply[250];
  size_t rlen = copyReply(reply, sizeof(reply), withUpdate);
  if (rlen) esp_now_send(mac_addr, (const uint8_t *)reply, rlen);
  if (withUpdate) otaOfferAt = millis();

  if (packetQueue) xQueueSend(packetQueue, &pkt, 0);
}

void processPacket(const IncomingPacket &pkt) {
  Serial.print("ESP-NOW Packet Received: ");
  Serial.println(pkt.json);

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, pkt.json);
  if (error) {
    Serial.print("JSON Parse Error: ");
    Serial.println(error.c_str());
    return;
  }

  // Extract parsed JSON payload attributes. The outdoor node does the tank
  // math (it knows the sensor geometry) and sends level_pct directly.
  float distance = doc["distance"] | -1.0f;
  int levelPct = doc["level_pct"] | -1;
  const char *level = doc["level"] | "error";
  int batteryPct = doc["battery"] | -1;
  bool charging = doc["charging"] | false;
  float battV = doc["batt_v"] | 0.0f;
  float solarV = doc["solar_v"] | 0.0f;
  float temp = doc["temp"] | -127.0f;
  int rainTips = doc["rain"] | 0;  // tips since the node's last acknowledged report
  int32_t seq = doc["seq"] | -1;
  const char *fw = doc["fw"] | "";
  uint32_t cv = doc["cv"] | 0;
  const char *ota = doc["ota"] | "";
  float distMin = doc["d_min"] | -1.0f;
  float distMax = doc["d_max"] | -1.0f;
  int pingsGood = doc["n_good"] | -1;

  // Node status for the admin page
  time_t nowTime = time(nullptr);
  if (nodeStatus.seen && seq >= 0 && nodeStatus.lastSeq >= 0 && seq > nodeStatus.lastSeq + 1)
    nodeStatus.missed += seq - nodeStatus.lastSeq - 1;
  nodeStatus.seen = true;
  memcpy(nodeStatus.mac, pkt.mac, 6);
  nodeStatus.lastSeenEpoch = (uint32_t)nowTime;
  nodeStatus.packets++;
  nodeStatus.lastSeq = seq;
  strlcpy(nodeStatus.fw, fw, sizeof(nodeStatus.fw));
  nodeStatus.cv = cv;
  strlcpy(nodeStatus.lastJson, pkt.json, sizeof(nodeStatus.lastJson));

  // Pending node firmware: done when the node reports the new md5, given up after 3 failures
  if (settings.pendingMd5[0]) {
    if (strlen(fw) == 8 && strncmp(fw, settings.pendingMd5, 8) == 0) {
      snprintf(settings.lastOtaResult, sizeof(settings.lastOtaResult), "updated to %s", fw);
      settings.pendingMd5[0] = '\0';
      settings.pendingAttempts = 0;
      settingsSave();
    } else if (strncmp(ota, "fail", 4) == 0) {
      settings.pendingAttempts++;
      snprintf(settings.lastOtaResult, sizeof(settings.lastOtaResult), "%s (try %u)", ota, settings.pendingAttempts);
      if (settings.pendingAttempts >= 3) {
        strlcat(settings.lastOtaResult, ", gave up", sizeof(settings.lastOtaResult));
        settings.pendingMd5[0] = '\0';
      }
      settingsSave();
    }
  }

  bool levelValid = levelPct >= 0 && strcmp(level, "error") != 0;
  currentState.levelState = !levelValid ? 2 : (strcmp(level, "full") == 0 ? 1 : 0);

  if (levelValid) {
    int percent = constrain(levelPct, 0, 100);

    // Status (compare with the last reading)
    if (percent > currentState.percentage) {
      currentState.status = "RISING";
    } else if (percent < currentState.percentage) {
      currentState.status = "FALLING";
    } else {
      currentState.status = "STABLE";
    }

    currentState.percentage = percent;
    currentState.sensorDistanceCm = distance;
  } else {
    // Sensor fault: keep the last known level, but still take battery and rain.
    Serial.println("Node reports no echo; keeping the last level.");
  }
  currentState.capacityGallons = settings.capacityGal;
  currentState.currentGallons = (int)((currentState.percentage / 100.0f) * currentState.capacityGallons);
  currentState.daysRemaining = currentState.currentGallons / currentState.dailyUse;
  if (batteryPct >= 0) currentState.batteryLevel = batteryPct;

  // Update timezone clock stamp
  struct tm timeInfo;
  char timeBuf[16];
  if (getLocalTime(&timeInfo)) {
    strftime(timeBuf, sizeof(timeBuf), "%I:%M %p", &timeInfo);
    currentState.updatedAt = timeBuf;
  } else {
    currentState.updatedAt = "NTP Error";
  }

  // Append telemetry to the microSD CSV
  DataRecord rec;
  rec.measured_on = (uint32_t)nowTime;
  rec.water_surface_dist_cm = levelValid ? distance : -1.0f;
  rec.estimated_gallons = currentState.currentGallons;
  rec.cistern_percentage = currentState.percentage;
  rec.battery_percentage = currentState.batteryLevel;
  rec.temp_c = temp;
  rec.rain_tips = (uint16_t)rainTips;
  rec.level_state = currentState.levelState;
  rec.batt_v = battV;
  rec.solar_v = solarV;
  rec.charging = charging;
  rec.seq = seq;
  strlcpy(rec.node_fw, fw, sizeof(rec.node_fw));
  rec.dist_min_cm = distMin;
  rec.dist_max_cm = distMax;
  rec.pings_good = (int8_t)pingsGood;
  logDataToSD(rec);

  // Reload trend matrices from microSD
  loadTrendDataFromSD();

  // Update display with active changes
  Serial.println("Pushed new frame to e-paper display.");
  drawDashboard(currentState);
  display.hibernate();

  // Update HomeSpan HomeKit Characteristics
  if (hkPercentageSensor) {
    hkPercentageSensor->setVal(currentState.percentage);
  }
  if (hkTempSensor && temp > -100.0f) {
    hkTempSensor->setVal(temp);
  }
  if (hkChargingState) {
    hkChargingState->setVal(charging ? 1 : 0);
  }
  if (hkBatteryLevel) {
    hkBatteryLevel->setVal(currentState.batteryLevel);
    if (currentState.batteryLevel < 20) {
      hkLowBattery->setVal(1); // Trigger Low Battery indicator in Apple Home
    } else {
      hkLowBattery->setVal(0);
    }
  }
}

// ============================================================================
// Arduino main entry loops
// ============================================================================
void setup()
{
  Serial.begin(115200);
  delay(500);
  Serial.println("\nCistern Display Node Booting...");
  settingsLoad();
  nodeStatus.lastSeq = -1;
  currentState.capacityGallons = settings.capacityGal;
  packetQueue = xQueueCreate(4, sizeof(IncomingPacket));
  chunkQueue = xQueueCreate(8, sizeof(ChunkRequest));

  // Power on display panel
  pinMode(EPD_PWR, OUTPUT);
  digitalWrite(EPD_PWR, HIGH);
  delay(10);

  // Initialize E-Paper SPI bus
  SPI.end();
  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
  
  display.init(115200, /*initial*/ true, /*reset ms*/ 50, /*pulldown rst*/ false);
  display.setRotation(0); // Landscape native mode

  // Initialize microSD Card on independent HSPI SPI lines
  Serial.println("Mounting microSD card...");
  pinMode(SD_PWR, OUTPUT);
  digitalWrite(SD_PWR, HIGH);
  delay(50);
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (!SD.begin(SD_CS, sdSPI)) {
    Serial.println("microSD initialization failed! Running in offline mode.");
  } else {
    Serial.println("microSD mounted successfully.");
    ensureCsvHeader();
    // Load historical trend points on boot
    loadTrendDataFromSD();
  }

  // Draw initial dashboard frame
  drawDashboard(currentState);
  display.hibernate();

  // Connect to Local Wi-Fi Router
  Serial.println("Connecting to Wi-Fi Network...");
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_19_5dBm);
  WiFi.setSleep(false);  // keep radio awake so ESP-NOW packets and OTA chunks aren't dropped
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  int wifiAttempts = 0;
  while (WiFi.status() != WL_CONNECTED && wifiAttempts < 40) {
    delay(500);
    Serial.print(".");
    wifiAttempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWi-Fi Connected! IP: " + WiFi.localIP().toString());
    clampWifiMtu();
    // Synchronize clock against NTP with Eastern Standard / Daylight timerules
    ensureNtpStarted();

    // Wait brief interval to confirm NTP sync
    struct tm ntpTime;
    int syncChecks = 0;
    while (!getLocalTime(&ntpTime) && syncChecks < 10) {
      delay(500);
      Serial.println("Waiting for NTP sync...");
      syncChecks++;
    }

    if (getLocalTime(&ntpTime)) {
      ntpSynced = true;
      Serial.println("NTP Clock sync complete.");
      char bootTimeBuf[16];
      strftime(bootTimeBuf, sizeof(bootTimeBuf), "%I:%M %p", &ntpTime);
      currentState.updatedAt = bootTimeBuf;
      loadTrendDataFromSD();
    }

    // Fetch 7-day forecast for 45778 and refresh the display with it
    bool weatherChanged = fetchWeatherForecast();
    if (ntpSynced || weatherChanged) {
      drawDashboard(currentState);
      display.hibernate();
    }
  } else {
    Serial.println("\nWi-Fi timeout. Standard offline mode active.");
  }

  // Always start the admin web server (port 8080); even if Wi-Fi finishes
  // connecting via HomeSpan a few seconds later, the socket binds on 0.0.0.0.
  adminWebBegin();
  rebuildReply();

  // Set up ESP-NOW Receiver
  if (esp_now_init() == ESP_OK) {
    Serial.println("ESP-NOW initialized successfully.");
    esp_now_register_recv_cb(onDataRecv);
  } else {
    Serial.println("ESP-NOW setup failed!");
  }

  // Initialize HomeSpan Access Server
  // HomeSpan needs the credentials to start HomeKit, mDNS and OTA. The sketch is
  // already connected, so it skips straight to starting those.
  homeSpan.setWifiCredentials(WIFI_SSID, WIFI_PASSWORD);
  homeSpan.setHostNameSuffix("");       // mDNS name: cistern.local
  homeSpan.enableOTA(ADMIN_PASS);       // pio run -e ota -t upload
  homeSpan.begin(Category::Sensors, "Cistern Gateway", "cistern");
  WiFi.setSleep(false);
  new CisternHomeKitDevice();
}

void loop()
{
  // Firmware chunks first: the node is awake and waiting on each one.
  ChunkRequest creq;
  while (chunkQueue && xQueueReceive(chunkQueue, &creq, 0) == pdTRUE) serveChunk(creq);
  bool transferring = otaFile && millis() - otaLastRequest < 3000;
  if (otaFile && !transferring) otaFile.close();  // idle: transfer over or abandoned
  bool otaPendingStart = otaOfferAt && (millis() - otaOfferAt < 5000);
  if (otaOfferAt && !otaPendingStart) otaOfferAt = 0;

  // Defer slow SD + e-paper work while an ESP-NOW OTA is starting or running
  // so chunk requests are answered within milliseconds instead of timing out.
  IncomingPacket pkt;
  if (!transferring && !otaPendingStart && packetQueue && xQueueReceive(packetQueue, &pkt, 0) == pdTRUE) {
    processPacket(pkt);
  }

  adminWebLoop();

  // Start NTP if Wi-Fi connected after setup() (e.g. via HomeSpan), and once
  // the clock locks in, reload the 7-day trend chart & clear any "NTP Error".
  if (!transferring && !otaPendingStart && WiFi.status() == WL_CONNECTED) {
    clampWifiMtu();
    ensureNtpStarted();
    if (!ntpSynced && time(nullptr) > 1700000000UL) {
      ntpSynced = true;
      struct tm timeInfo;
      if (getLocalTime(&timeInfo)) {
        char timeBuf[16];
        strftime(timeBuf, sizeof(timeBuf), "%I:%M %p", &timeInfo);
        if (currentState.updatedAt == "Waiting..." || currentState.updatedAt == "NTP Error") {
          currentState.updatedAt = timeBuf;
        }
      }
      loadTrendDataFromSD();
      drawDashboard(currentState);
      display.hibernate();
      Serial.println("NTP Clock synced in background; dashboard refreshed.");
    }

    // Periodic 7-day forecast refresh (every 3h, or retry after 5m on failure)
    unsigned long waitMs = weatherForecast.valid ? WEATHER_REFRESH_MS : WEATHER_RETRY_MS;
    if (lastWeatherAttemptMs == 0 || millis() - lastWeatherAttemptMs >= waitMs) {
      if (fetchWeatherForecast()) {
        drawDashboard(currentState);
        display.hibernate();
      }
    }
  }

  // The reply tells the node our channel; rebuild it if the router moves us.
  static uint8_t replyChannel = 0;
  if (WiFi.channel() != replyChannel) { replyChannel = WiFi.channel(); rebuildReply(); }

  // Continuously poll HomeSpan to respond to Apple HomeKit client requests
  homeSpan.poll();
  delay(transferring ? 1 : 10);  // answer chunk requests quickly during a node update
}
