#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include "secrets.h"
#include <WiFi.h>
#include <esp_now.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <FS.h>
#include <HomeSpan.h>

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

// microSD SPI Pins (Independent HSPI bus)
#define SD_CS 39
#define SD_SCK 40
#define SD_MOSI 41
#define SD_MISO 38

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
  int trend[7];          // 0-100, oldest -> newest
  int rain[7];           // rainfall in hundredths of an inch (in * 100)
  uint8_t weather[7];    // 0=sun, 1=cloud-outline, 2=rain, 3=partly-cloudy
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
  uint16_t rain_tips;            // cumulative storm tips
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
void logDataToSD(const DataRecord &record) {
  File file = SD.open("/cistern_history.csv", FILE_APPEND);
  if (!file) {
    // If append fails, attempt to create a new file with headers
    file = SD.open("/cistern_history.csv", FILE_WRITE);
    if (file) {
      file.println("measured_on,water_surface_dist_cm,estimated_gallons,cistern_percentage,battery_percentage,temp_c,rain_tips");
    }
  }
  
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
    file.println(record.rain_tips);
    file.close();
    Serial.println("Data successfully written to microSD CSV.");
  } else {
    Serial.println("CRITICAL: Failed to write data to microSD card!");
  }
}

// Parses the CSV file to load the last 7 days of midnight aggregates
void loadTrendDataFromSD() {
  File file = SD.open("/cistern_history.csv", FILE_READ);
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
  
  // Populate our dashboard arrays
  for (int i = 0; i < 7; i++) {
    if (dayHasData[i]) {
      currentState.trend[i] = latestPercent[i];
      // Store rainfall in hundredths of an inch (MISOL spec: 0.3 mm ≈ 0.0118 in per tip)
      const float INCHES_PER_TIP = 0.3f / 25.4f;
      float rainIn = dailyRainTips[i] * INCHES_PER_TIP;
      currentState.rain[i] = (int)lroundf(rainIn * 100.0f);

      // Basic weather rule based on daily rainfall in inches
      if (rainIn > 0.08f) {
        currentState.weather[i] = 2; // Rain cloud
      } else if (rainIn > 0.005f) {
        currentState.weather[i] = 3; // Partly cloudy
      } else {
        currentState.weather[i] = 0; // Sun
      }
    }
  }
  Serial.println("Trend data reloaded successfully.");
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

    // ---------- RIGHT PANEL: Weather Row + 7-Day Chart (x = 486 .. 784) ----------
    const int rX0 = 486, rX1 = 784;
    const int rW = rX1 - rX0;

    // Weather forecast titles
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

      int dayIndex = (currentDayOfWeek - (6 - i) + 7) % 7;
      display.getTextBounds(days[dayIndex], 0, 0, &bx, &by, &bw, &bh);
      display.setCursor(ix - bw / 2 - bx, 54);
      display.print(days[dayIndex]);
    }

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
    drawCenteredText("Level Trend & Rain (in)", rX0, rX1, gY1 + 19);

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
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len) {
  const uint8_t *mac_addr = recv_info->src_addr;
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
#endif
  char incomingMsg[len + 1];
  memcpy(incomingMsg, data, len);
  incomingMsg[len] = '\0';
  
  Serial.print("ESP-NOW Packet Received: ");
  Serial.println(incomingMsg);
  
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, incomingMsg);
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
  float temp = doc["temp"] | -127.0f;
  int rainTips = doc["rain"] | 0;  // tips since the node's last acknowledged report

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
    currentState.currentGallons = (int)((percent / 100.0f) * currentState.capacityGallons);
    currentState.daysRemaining = currentState.currentGallons / currentState.dailyUse;
  } else {
    // Sensor fault: keep the last known level, but still take battery and rain.
    Serial.println("Node reports no echo; keeping the last level.");
  }
  if (batteryPct >= 0) currentState.batteryLevel = batteryPct;

  // 4. Update timezone clock stamp
  time_t nowTime = time(nullptr);
  struct tm timeInfo;
  char timeBuf[16];
  if (getLocalTime(&timeInfo)) {
    strftime(timeBuf, sizeof(timeBuf), "%I:%M %p", &timeInfo);
    currentState.updatedAt = timeBuf;
  } else {
    currentState.updatedAt = "NTP Error";
  }
  
  // 5. Append telemetry to the microSD CSV
  DataRecord rec;
  rec.measured_on = (uint32_t)nowTime;
  rec.water_surface_dist_cm = levelValid ? distance : -1.0f;
  rec.estimated_gallons = currentState.currentGallons;
  rec.cistern_percentage = currentState.percentage;
  rec.battery_percentage = currentState.batteryLevel;
  rec.temp_c = temp;
  rec.rain_tips = (uint16_t)rainTips;
  logDataToSD(rec);
  
  // 6. Reload trend matrices from microSD
  loadTrendDataFromSD();
  
  // 7. Update display with active changes
  Serial.println("Pushed new frame to e-paper display.");
  drawDashboard(currentState);
  display.hibernate();
  
  // 8. Update HomeSpan HomeKit Characteristics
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
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (!SD.begin(SD_CS, sdSPI)) {
    Serial.println("microSD initialization failed! Running in offline mode.");
  } else {
    Serial.println("microSD mounted successfully.");
    // Load historical trend points on boot
    loadTrendDataFromSD();
  }

  // Draw initial dashboard frame
  drawDashboard(currentState);
  display.hibernate();

  // Connect to Local Wi-Fi Router
  Serial.println("Connecting to Wi-Fi Network...");
  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  int wifiAttempts = 0;
  while (WiFi.status() != WL_CONNECTED && wifiAttempts < 20) {
    delay(500);
    Serial.print(".");
    wifiAttempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWi-Fi Connected! IP: " + WiFi.localIP().toString());
    // Synchronize clock against NTP with Eastern Standard / Daylight timerules
    configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");
    
    // Wait brief interval to confirm NTP sync
    struct tm ntpTime;
    int syncChecks = 0;
    while (!getLocalTime(&ntpTime) && syncChecks < 10) {
      delay(500);
      Serial.println("Waiting for NTP sync...");
      syncChecks++;
    }
    
    if (getLocalTime(&ntpTime)) {
      Serial.println("NTP Clock sync complete.");
      char bootTimeBuf[16];
      strftime(bootTimeBuf, sizeof(bootTimeBuf), "%I:%M %p", &ntpTime);
      currentState.updatedAt = bootTimeBuf;
    }
  } else {
    Serial.println("\nWi-Fi timeout. Standard offline mode active.");
  }

  // Set up ESP-NOW Receiver
  if (esp_now_init() == ESP_OK) {
    Serial.println("ESP-NOW initialized successfully.");
    esp_now_register_recv_cb(onDataRecv);
  } else {
    Serial.println("ESP-NOW setup failed!");
  }

  // Initialize HomeSpan Access Server
  homeSpan.begin(Category::Sensors, "Cistern Gateway");
  new CisternHomeKitDevice();
}

void loop()
{
  // Continuously poll HomeSpan to respond to Apple HomeKit client requests
  homeSpan.poll();
  delay(10);
}
