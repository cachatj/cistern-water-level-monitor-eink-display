#include "admin_web.h"
#include "admin_page.h"
#include "cistern_shared.h"
#include "secrets.h"
#include <WebServer.h>
#include <WiFi.h>
#include <lwip/netif.h>
#include <SD.h>
#include <Update.h>
#include <MD5Builder.h>
#include <ArduinoJson.h>
#include <vector>

#ifndef ADMIN_USER
#define ADMIN_USER "admin"
#endif
#ifndef ADMIN_PASS
#error "Add #define ADMIN_PASS \"...\" to include/secrets.h"
#endif

void loadTrendDataFromSD();  // main.cpp
void clearHistoryCsv();      // main.cpp

static WebServer server(8080);
static bool restartPending = false;
static unsigned long restartAt = 0;

// ESP32 app images start with 0xE9; bytes 12-13 hold the target chip id.
static const uint16_t CHIP_ID_ESP32   = 0x0000;  // outdoor node
static const uint16_t CHIP_ID_ESP32S3 = 0x0009;  // this CrowPanel

static bool requireAuth() {
  if (server.authenticate(ADMIN_USER, ADMIN_PASS)) return true;
  server.requestAuthentication(BASIC_AUTH, "Cistern admin");
  return false;
}

static bool imageHeaderOk(const uint8_t *buf, size_t len, uint16_t chipId) {
  if (len < 16 || buf[0] != 0xE9) return false;
  uint16_t id = buf[12] | (buf[13] << 8);
  return id == chipId;
}

// ---- Pages and data ---------------------------------------------------------
static void handleRoot() {
  if (!requireAuth()) return;
  const size_t total = strlen_P(ADMIN_PAGE_HTML);
  server.setContentLength(total);
  server.send(200, "text/html", "");
  WiFiClient client = server.client();
  size_t off = 0;
  unsigned long lastProgress = millis();
  while (off < total && client.connected()) {
    size_t chunk = total - off;
    if (chunk > 576) chunk = 576;
    size_t written = client.write(reinterpret_cast<const uint8_t *>(ADMIN_PAGE_HTML + off), chunk);
    if (written > 0) {
      off += written;
      lastProgress = millis();
    } else if (millis() - lastProgress > 10000) {
      break;
    }
    yield();
  }
}

static void handleStatus() {
  if (!requireAuth()) return;
  JsonDocument doc;

  JsonObject node = doc["node"].to<JsonObject>();
  node["seen"] = nodeStatus.seen;
  if (nodeStatus.seen) {
    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X", nodeStatus.mac[0], nodeStatus.mac[1],
             nodeStatus.mac[2], nodeStatus.mac[3], nodeStatus.mac[4], nodeStatus.mac[5]);
    node["mac"] = mac;
    node["last_seen"] = nodeStatus.lastSeenEpoch;
    node["packets"] = nodeStatus.packets;
    node["missed"] = nodeStatus.missed;
    node["fw"] = nodeStatus.fw;
    node["cv"] = nodeStatus.cv;
    JsonDocument last;
    if (!deserializeJson(last, nodeStatus.lastJson)) node["last"] = last;
  }

  JsonObject s = doc["settings"].to<JsonObject>();
  s["gap_cm"] = settings.gapCm;
  s["interval_min"] = settings.intervalMin;
  s["capacity_gal"] = settings.capacityGal;
  s["mm_per_tip"] = settings.mmPerTip;
  s["cv"] = settings.configVer;

  JsonObject ota = doc["node_ota"].to<JsonObject>();
  ota["pending_md5"] = settings.pendingMd5;
  ota["pending_size"] = settings.pendingSize;
  ota["attempts"] = settings.pendingAttempts;
  ota["last_result"] = settings.lastOtaResult;

  JsonObject panel = doc["panel"].to<JsonObject>();
  panel["ip"] = WiFi.localIP().toString();
  panel["rssi"] = WiFi.RSSI();
  panel["channel"] = WiFi.channel();
  panel["mtu"] = netif_default ? (int)netif_default->mtu : 0;
  panel["uptime_s"] = millis() / 1000;
  panel["now"] = (uint32_t)time(nullptr);
  panel["heap_free"] = ESP.getFreeHeap();
  panel["fw"] = ESP.getSketchMD5().substring(0, 8);
  panel["sd_ok"] = SD.cardType() != CARD_NONE;
  if (SD.cardType() != CARD_NONE) {
    panel["sd_total_mb"] = (uint32_t)(SD.totalBytes() / (1024 * 1024));
    panel["sd_used_mb"] = (uint32_t)(SD.usedBytes() / (1024 * 1024));
  }
  panel["weather_ok"] = weatherForecast.valid;
  panel["weather_updated"] = weatherForecast.updatedEpoch;
  if (weatherForecast.valid) {
    JsonArray wmo = panel["forecast_wmo"].to<JsonArray>();
    for (int i = 0; i < 7; i++) wmo.add(weatherForecast.wmo[i]);
  }

  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handleCsv() {
  if (!requireAuth()) return;
  File f = SD.open(HISTORY_CSV_PATH, FILE_READ);
  if (!f) {
    server.send(404, "text/plain", "No history on the microSD card yet");
    return;
  }
  const size_t total = f.size();
  server.sendHeader("Content-Disposition", "attachment; filename=\"cistern_history.csv\"");
  server.setContentLength(total);
  server.send(200, "text/csv", "");
  WiFiClient client = server.client();
  uint8_t buf[576];
  size_t sent = 0;
  unsigned long lastProgress = millis();
  while (sent < total && client.connected()) {
    size_t n = f.read(buf, sizeof(buf));
    if (n == 0) break;
    size_t off = 0;
    while (off < n && client.connected()) {
      size_t w = client.write(buf + off, n - off);
      if (w > 0) {
        off += w;
        sent += w;
        lastProgress = millis();
      } else if (millis() - lastProgress > 10000) {
        break;
      }
      yield();
    }
    if (off < n) break;
  }
  f.close();
}

static void handleSettings() {
  if (!requireAuth()) return;
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain"))) {
    server.send(400, "text/plain", "Bad JSON");
    return;
  }
  float gap = in["gap_cm"] | settings.gapCm;
  int interval = in["interval_min"] | (int)settings.intervalMin;
  long cap = in["capacity_gal"] | (long)settings.capacityGal;
  float mm = in["mm_per_tip"] | settings.mmPerTip;
  if (gap < 0 || gap > 80 || interval < 1 || interval > 240 || cap < 50 || cap > 50000 || mm < 0.05f || mm > 2.0f) {
    server.send(400, "text/plain", "Out of range: gap 0-80 cm, interval 1-240 min, capacity 50-50000 gal, mm/tip 0.05-2");
    return;
  }
  bool nodeChange = gap != settings.gapCm || interval != settings.intervalMin;
  settings.gapCm = gap;
  settings.intervalMin = interval;
  settings.capacityGal = cap;
  settings.mmPerTip = mm;
  if (nodeChange) settings.configVer++;
  settingsSave();
  handleStatus();
}

// Remove history rows by timestamp, e.g. readings logged during a test.
// Body: {"measured_on":[1797177475, ...]} (a single number also works).
static void handleHistoryDelete() {
  if (!requireAuth()) return;
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain"))) {
    server.send(400, "text/plain", "Bad JSON");
    return;
  }
  std::vector<String> prefixes;
  JsonVariant v = in["measured_on"];
  if (v.is<JsonArray>()) {
    for (JsonVariant t : v.as<JsonArray>()) prefixes.push_back(String(t.as<uint32_t>()) + ",");
  } else if (v.is<uint32_t>()) {
    prefixes.push_back(String(v.as<uint32_t>()) + ",");
  }
  if (prefixes.empty()) {
    server.send(400, "text/plain", "Give measured_on as a number or a list of numbers");
    return;
  }

  File src = SD.open(HISTORY_CSV_PATH, FILE_READ);
  if (!src) {
    server.send(404, "text/plain", "No history file");
    return;
  }
  SD.remove("/history.new");
  File dst = SD.open("/history.new", FILE_WRITE);
  if (!dst) {
    src.close();
    server.send(500, "text/plain", "Can't write to microSD");
    return;
  }
  int removed = 0, kept = 0;
  while (src.available()) {
    String line = src.readStringUntil('\n');
    bool drop = false;
    for (const String &p : prefixes) if (line.startsWith(p)) { drop = true; break; }
    if (drop) { removed++; continue; }
    dst.print(line);
    dst.print('\n');
    kept++;
  }
  src.close();
  dst.close();
  if (removed) {
    SD.remove(HISTORY_CSV_PATH);
    SD.rename("/history.new", HISTORY_CSV_PATH);
    loadTrendDataFromSD();  // the e-paper picks it up on its next redraw
  } else {
    SD.remove("/history.new");
  }
  server.send(200, "application/json", "{\"removed\":" + String(removed) + ",\"kept\":" + String(kept) + "}");
}

static void handleHistoryClear() {
  if (!requireAuth()) return;
  if (SD.cardType() == CARD_NONE) {
    server.send(500, "text/plain", "No microSD card");
    return;
  }
  clearHistoryCsv();
  server.send(200, "application/json", "{\"cleared\":true,\"rows\":0}");
}

// Download the queued node image (the node itself gets it over ESP-NOW).
static void handleNodeBin() {
  if (!requireAuth()) return;
  if (!settings.pendingMd5[0]) {
    server.send(404, "text/plain", "No node update pending");
    return;
  }
  File f = SD.open(NODE_BIN_PATH, FILE_READ);
  if (!f) {
    server.send(404, "text/plain", "node.bin missing");
    return;
  }
  server.sendHeader("x-MD5", settings.pendingMd5);
  server.streamFile(f, "application/octet-stream");
  f.close();
}

static void handleCancelNodeUpdate() {
  if (!requireAuth()) return;
  settings.pendingMd5[0] = '\0';
  settings.pendingSize = 0;
  settings.pendingAttempts = 0;
  strlcpy(settings.lastOtaResult, "cancelled", sizeof(settings.lastOtaResult));
  settingsSave();
  SD.remove(NODE_BIN_PATH);
  handleStatus();
}

// ---- Firmware uploads ---------------------------------------------------------
// Node: stored on SD, md5 computed while it streams in, then queued.
static File nodeUploadFile;
static MD5Builder nodeMd5;
static bool nodeUploadOk = false;
static String nodeUploadErr;

static void handleNodeUploadChunk() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    nodeUploadOk = false;
    nodeUploadErr = "";
    if (!server.authenticate(ADMIN_USER, ADMIN_PASS)) { nodeUploadErr = "auth"; return; }
    if (SD.cardType() == CARD_NONE) { nodeUploadErr = "No microSD card"; return; }
    SD.remove("/node.tmp");
    nodeUploadFile = SD.open("/node.tmp", FILE_WRITE);
    if (!nodeUploadFile) { nodeUploadErr = "Can't write to microSD"; return; }
    nodeMd5.begin();
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!nodeUploadFile) return;
    if (up.totalSize == 0 && !imageHeaderOk(up.buf, up.currentSize, CHIP_ID_ESP32)) {
      nodeUploadErr = "Not an ESP32 (outdoor node) firmware image";
      nodeUploadFile.close();
      return;
    }
    nodeMd5.add(up.buf, up.currentSize);
    if (nodeUploadFile.write(up.buf, up.currentSize) != up.currentSize) {
      nodeUploadErr = "microSD write failed";
      nodeUploadFile.close();
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!nodeUploadFile) return;
    nodeUploadFile.close();
    nodeMd5.calculate();
    SD.remove(NODE_BIN_PATH);
    SD.rename("/node.tmp", NODE_BIN_PATH);
    strlcpy(settings.pendingMd5, nodeMd5.toString().c_str(), sizeof(settings.pendingMd5));
    settings.pendingSize = up.totalSize;
    settings.pendingAttempts = 0;
    strlcpy(settings.lastOtaResult, "queued", sizeof(settings.lastOtaResult));
    settingsSave();
    nodeUploadOk = true;
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (nodeUploadFile) nodeUploadFile.close();
    nodeUploadErr = "Upload aborted";
  }
}

static void handleNodeUploadDone() {
  if (!requireAuth()) return;
  if (nodeUploadOk) handleStatus();
  else server.send(400, "text/plain", nodeUploadErr.length() ? nodeUploadErr : "Upload failed");
}

// CrowPanel: flashed straight into the other OTA slot, then restart.
static bool panelUploadAuthed = false;
static String panelUploadErr;

static void handlePanelUploadChunk() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    panelUploadErr = "";
    panelUploadAuthed = server.authenticate(ADMIN_USER, ADMIN_PASS);
    if (!panelUploadAuthed) { panelUploadErr = "auth"; return; }
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) panelUploadErr = Update.errorString();
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!panelUploadAuthed || panelUploadErr.length()) return;
    if (up.totalSize == 0 && !imageHeaderOk(up.buf, up.currentSize, CHIP_ID_ESP32S3)) {
      panelUploadErr = "Not an ESP32-S3 (CrowPanel) firmware image";
      Update.abort();
      return;
    }
    if (Update.write(up.buf, up.currentSize) != up.currentSize) panelUploadErr = Update.errorString();
  } else if (up.status == UPLOAD_FILE_END) {
    if (!panelUploadAuthed || panelUploadErr.length()) return;
    if (!Update.end(true)) panelUploadErr = Update.errorString();
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    panelUploadErr = "Upload aborted";
  }
}

static void handlePanelUploadDone() {
  if (!requireAuth()) return;
  if (panelUploadErr.length() || !Update.isFinished()) {
    server.send(400, "text/plain", panelUploadErr.length() ? panelUploadErr : "Update incomplete");
    return;
  }
  server.send(200, "text/plain", "Update OK. Restarting...");
  restartPending = true;
  restartAt = millis() + 1500;
}

// ---- Setup ----------------------------------------------------------------------
void adminWebBegin() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/data.csv", HTTP_GET, handleCsv);
  server.on("/api/settings", HTTP_POST, handleSettings);
  server.on("/node.bin", HTTP_GET, handleNodeBin);
  server.on("/api/history/delete", HTTP_POST, handleHistoryDelete);
  server.on("/api/history/clear",  HTTP_POST, handleHistoryClear);
  server.on("/api/node/firmware", HTTP_POST, handleNodeUploadDone, handleNodeUploadChunk);
  server.on("/api/node/cancel", HTTP_POST, handleCancelNodeUpdate);
  server.on("/api/update", HTTP_POST, handlePanelUploadDone, handlePanelUploadChunk);
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();
  Serial.printf("Admin page: http://%s:8080/\n", WiFi.localIP().toString().c_str());
}

void adminWebLoop() {
  server.handleClient();
  if (restartPending && (long)(millis() - restartAt) >= 0) ESP.restart();
}
