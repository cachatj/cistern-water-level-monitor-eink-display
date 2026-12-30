#include "cistern_shared.h"
#include <Preferences.h>
#include <WiFi.h>
#include <ArduinoJson.h>

Settings settings;
NodeStatus nodeStatus = {};
WeatherForecast weatherForecast = {false, 0, {-1,-1,-1,-1,-1,-1,-1}, {0,0,0,0,0,0,0}, {{0}}};

static Preferences prefs;
static portMUX_TYPE replyMux = portMUX_INITIALIZER_UNLOCKED;
static char replyBuf[250], replyBufNoCmd[250];
static size_t replyLen = 0, replyLenNoCmd = 0;

void settingsLoad() {
  prefs.begin("cistern", true);
  settings.gapCm       = prefs.getFloat("gap", 27.5f);
  settings.intervalMin = prefs.getUShort("int", 20);
  settings.capacityGal = prefs.getUInt("cap", 1600);
  settings.mmPerTip    = prefs.getFloat("mmtip", 0.3f);
  settings.configVer   = prefs.getUInt("cv", 1);
  prefs.getString("pmd5", settings.pendingMd5, sizeof(settings.pendingMd5));
  settings.pendingSize     = prefs.getUInt("psize", 0);
  settings.pendingAttempts = prefs.getUChar("ptries", 0);
  prefs.getString("otares", settings.lastOtaResult, sizeof(settings.lastOtaResult));
  prefs.end();
  rebuildReply();
}

void settingsSave() {
  prefs.begin("cistern", false);
  prefs.putFloat("gap", settings.gapCm);
  prefs.putUShort("int", settings.intervalMin);
  prefs.putUInt("cap", settings.capacityGal);
  prefs.putFloat("mmtip", settings.mmPerTip);
  prefs.putUInt("cv", settings.configVer);
  prefs.putString("pmd5", settings.pendingMd5);
  prefs.putUInt("psize", settings.pendingSize);
  prefs.putUChar("ptries", settings.pendingAttempts);
  prefs.putString("otares", settings.lastOtaResult);
  prefs.end();
  rebuildReply();
}

void rebuildReply() {
  JsonDocument doc;
  doc["cv"] = settings.configVer;
  doc["gap"] = serialized(String(settings.gapCm, 1));
  doc["int"] = settings.intervalMin;
  uint8_t ch = WiFi.channel();
  if (ch) doc["ch"] = ch;  // lets the node move to this exact channel
  char plain[250];
  size_t plainLen = serializeJson(doc, plain, sizeof(plain));
  if (settings.pendingMd5[0]) {
    doc["cmd"] = "update";
    doc["size"] = settings.pendingSize;  // the node pulls it over ESP-NOW in 240-byte chunks
    doc["md5"] = settings.pendingMd5;
  }
  char tmp[250];
  size_t len = serializeJson(doc, tmp, sizeof(tmp));
  portENTER_CRITICAL(&replyMux);
  memcpy(replyBuf, tmp, len);
  replyLen = len;
  memcpy(replyBufNoCmd, plain, plainLen);
  replyLenNoCmd = plainLen;
  portEXIT_CRITICAL(&replyMux);
}

size_t copyReply(char *buf, size_t cap, bool withUpdate) {
  portENTER_CRITICAL(&replyMux);
  const char *src = withUpdate ? replyBuf : replyBufNoCmd;
  size_t n = withUpdate ? replyLen : replyLenNoCmd;
  size_t len = n < cap ? n : cap;
  memcpy(buf, src, len);
  portEXIT_CRITICAL(&replyMux);
  return len;
}
