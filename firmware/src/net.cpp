// WiFi and the web page (see net.h).
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <math.h>
#include <stdarg.h>
#include <time.h>
#include "settings.h"  // STATION, before the page is chosen
#include "ble.h"
#include "clock.h"
#include "history.h"
#include "hw.h"
#include "mesh.h"
#include "meshproto.h"
#include "net.h"
#if STATION
#include "mesh/lora.h"
#include "station_page.h"
#include "traffic.h"
#else
#include "net_page.h"
#endif
#include "power.h"
#include "sensors.h"
#if __has_include("secrets.h")
#include "secrets.h"  // your home WiFi, optional, kept out of git
#endif
#ifndef WIFI_HOME_SSID
#define WIFI_HOME_SSID ""
#define WIFI_HOME_PASS ""
#endif

namespace {

constexpr uint32_t JOIN_TIMEOUT_MS = 15000;  // then the hotspot instead (with the app open)
constexpr uint32_t REJOIN_MS = 30000;        // WiFi always: try the home network again this often
constexpr time_t VALID_TIME = 1700000000;    // NTP has set the clock once time() is past this

// The station's Firmware page looks for this in a .bin before uploading it, so
// the handheld build can't end up on the station by mistake.
const char BUILD_TAG[] = "MESHTHINGY-BUILD:"
#if STATION
    "station";
#else
    "handheld";
#endif

WebServer server(80);
NetMode mode = NetMode::Off;
uint32_t joinStarted = 0, restartAt = 0;
bool clockSynced = false;
bool appOpen = false;       // the WiFi app is on screen: hotspot fallback allowed
bool applyPending = false;  // Settings > WiFi changed while serving a request
int updateProgress = -1;
char homeSsid[33], homePass[64], apSsid[24], apPass[12], address[16];

void loadPrefs() {
  Preferences prefs;
  prefs.begin("wifi", false);
  // Until the web page saves one, the network compiled in from secrets.h
  strlcpy(homeSsid, prefs.getString("ssid", WIFI_HOME_SSID).c_str(), sizeof homeSsid);
  strlcpy(homePass, prefs.getString("pass", WIFI_HOME_PASS).c_str(), sizeof homePass);
  String ap = prefs.getString("appass", "");
  if (ap.length() < 8) {
    const char *chars = "abcdefghjkmnpqrstuvwxyz23456789";  // no 0/o, 1/l/i
    char p[9];
    for (int i = 0; i < 8; i++) p[i] = chars[esp_random() % strlen(chars)];
    p[8] = 0;
    ap = p;
    prefs.putString("appass", ap);
  }
  strlcpy(apPass, ap.c_str(), sizeof apPass);
  prefs.end();
  snprintf(apSsid, sizeof apSsid, "meshthingy-%04lx", (unsigned long)(meshNodeNum() & 0xFFFF));
}

void startHotspot() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(apSsid, apPass);
  strlcpy(address, WiFi.softAPIP().toString().c_str(), sizeof address);
  mode = NetMode::Hotspot;
  Serial.printf("WiFi:    hotspot %s at %s\n", apSsid, address);
}

// ---- JSON ----

void addf(String &out, const char *fmt, ...) {
  char buf[160];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  out += buf;
}

void addStr(String &out, const char *s) {
  out += '"';
  for (; *s; s++) {
    char c = *s;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if ((uint8_t)c < 0x20) {
      addf(out, "\\u%04x", c);
    } else {
      out += c;
    }
  }
  out += '"';
}

void addKey(String &out, const char *key, const char *value) {
  addf(out, "\"%s\":", key);
  addStr(out, value);
}

void sendJson(const String &body) { server.send(200, "application/json", body); }

void sendResult(bool ok, const char *error = "") {
  String out = ok ? "{\"ok\":true}" : "{\"ok\":false,";
  if (!ok) {
    addKey(out, "error", error);
    out += '}';
  }
  sendJson(out);
}

const char *statusName(MsgStatus s) {
  switch (s) {
    case MsgStatus::Queued: return "queued";
    case MsgStatus::Sent: return "sent";
    case MsgStatus::Relayed: return "relayed";
    case MsgStatus::Delivered: return "delivered";
    case MsgStatus::Failed: return "failed";
    default: return "received";
  }
}

// The precision "Approx" uses: the primary channel's (15 in Taiwan), else stock's 13
unsigned approxBits() {
  const mt::ChannelSettings *c = meshChannelSettingsAt(0);
  return c && c->precision && c->precision < 32 ? c->precision : 13;
}

const char *modeName() {
  switch (mode) {
    case NetMode::Joining: return "joining";
    case NetMode::Home: return "home network";
    case NetMode::Hotspot: return "hotspot";
    default: return "off";
  }
}

// ---- API ----

void addChannels(String &out) {
  out += '[';
  for (int i = 0; i < meshChannelCount(); i++) {
    if (i) out += ',';
    addStr(out, meshChannelName(i));
  }
  out += ']';
}

void apiStatus() {
  const BatteryInfo &b = battery();
  const Readings &r = sensorsRead();
  const MeshStats &s = meshStats();
  char id[12];
  snprintf(id, sizeof id, "!%08lx", (unsigned long)meshNodeNum());
  String out = "{";
  addKey(out, "name", meshLongName());
  out += ',';
  addKey(out, "id", id);
  addf(out, ",\"uptime\":%lu", (unsigned long)(esp_timer_get_time() / 1000000));  // millis() wraps at 49 days
  addf(out, ",\"clock\":{\"ok\":%s,\"mesh\":%s,\"unix\":%lu}", clockValid() ? "true" : "false",
       clockFromMesh() ? "true" : "false", (unsigned long)(clockValid() ? time(nullptr) : 0));
  addf(out, ",\"battery\":{\"percent\":%d,\"cell\":%.3f,\"vsys\":%.3f,", b.percent, b.cell, b.vsys);
  addKey(out, "state", chargeStateName(b.state));
  out += '}';
  if (r.bmeOk && !isnan(r.tempC)) {
    addf(out, ",\"env\":{\"t\":%.2f,\"rh\":%.1f,\"p\":%.2f}", r.tempC, r.humidity, r.pressureHpa);
  } else {
    out += ",\"env\":null";
  }
  addf(out, ",\"gps\":{\"fix\":%s,\"lat\":%.6f,\"lng\":%.6f,\"alt\":%.0f,\"sats\":%lu}", r.gpsFix ? "true" : "false",
       r.lat, r.lng, r.altM, (unsigned long)r.gpsSats);
  {
    // What the mesh is told: the fixed position or the GPS, and how precisely
    double lat = 0, lng = 0;
    float alt = 0;
    bool have = meshOwnPosition(lat, lng, alt);
    addf(out, ",\"pos\":{\"fixed\":%s,\"have\":%s,\"lat\":%.7f,\"lng\":%.7f,\"alt\":%.0f,\"share\":%u,\"bits\":%u}",
         settings.fixedPos ? "true" : "false", have ? "true" : "false", lat, lng, alt, settings.sharePos, approxBits());
  }
  out += ",\"mesh\":{";
  addKey(out, "status", meshStatus());
  out += ',';
  addKey(out, "region", meshRegionName());
  out += ',';
  addKey(out, "preset", meshPresetName());
  addf(out, ",\"freq\":%.3f,\"slot\":%u,\"hopLimit\":%u,\"power\":%d,\"rx\":%lu,\"tx\":%lu,\"relayed\":%lu",
       meshFrequency(), settings.freqSlot, settings.hopLimit, meshTxPower(), (unsigned long)s.rx, (unsigned long)s.tx,
       (unsigned long)s.relayed);
  addf(out, ",\"air\":%.2f,\"chUtil\":%.2f,\"echoes\":%lu,\"toUs\":%lu,\"mqtt\":%s", s.airUtilTx, s.chUtil,
       (unsigned long)s.echoes, (unsigned long)s.toUs, meshOkToMqtt() ? "true" : "false");
  addf(out, ",\"nodes\":%d,\"unread\":%d,\"channels\":", meshNodeCount(), meshUnread());
  addChannels(out);
  out += '}';
  out += ",\"wifi\":{";
  addKey(out, "mode", modeName());
  out += ',';
  addKey(out, "ssid", netSsid());
  out += ',';
  addKey(out, "ip", address);
  addf(out, "},\"ble\":{\"on\":%s,\"pin\":\"%06lu\"}}", bluetoothOn() ? "true" : "false", (unsigned long)blePin());
  sendJson(out);
}

void apiMessages() {
  String out = "[";
  char name[12];
  for (int i = 0; i < meshMessageCount(); i++) {
    const MeshMessage &m = meshMessageAt(i);
    if (i) out += ',';
    out += '{';
    addKey(out, "text", m.text);
    out += ',';
    addKey(out, "fromName", meshNodeName(m.from, name, sizeof name));
    out += ',';
    addKey(out, "toName", meshNodeName(m.to, name, sizeof name));
    out += ',';
    addKey(out, "status", statusName(m.status));
    out += ',';
    addKey(out, "channel", meshChannelName(m.channel));
    addf(out, ",\"mine\":%s,\"time\":%lu,\"snr\":%.1f,\"hops\":%d}", m.from == meshNodeNum() ? "true" : "false",
         (unsigned long)m.time, m.snr, m.hops);
  }
  out += ']';
  meshMarkAllRead();
  sendJson(out);
}

// Long answers go out in pieces as they are written (80-300 nodes, a week of
// traffic): a single String would need the whole size in one block.
void beginChunks(const char *type = "application/json") {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, type, "");
}

void chunk(String &out, size_t atLeast = 1200) {
  if (out.length() < atLeast || !out.length()) return;
  server.sendContent(out);
  out = "";
}

void endChunks(String &out) {
  chunk(out, 1);
  server.sendContent("");
}

void apiNodes() {
  beginChunks();
  String out = "[";
  char id[12];
  for (int i = 0; i < meshNodeCount(); i++) {
    const MeshNode &n = meshNodeAt(i);
    if (i) out += ',';
    snprintf(id, sizeof id, "!%08lx", (unsigned long)n.num);
    out += '{';
    addKey(out, "id", id);
    out += ',';
    addKey(out, "short", n.hasUser ? n.shortName : "");
    out += ',';
    addKey(out, "long", n.hasUser ? n.longName : "");
    if (n.heardMs) addf(out, ",\"ago\":%lu", (unsigned long)((millis() - n.heardMs) / 1000));
    else if (n.heardTime && clockValid()) addf(out, ",\"ago\":%lu", (unsigned long)(time(nullptr) - n.heardTime));
    else out += ",\"ago\":null";
    addf(out, ",\"snr\":%.1f,\"rssi\":%d,\"hops\":%d,\"battery\":%u", n.snr, n.rssi, n.hops, n.battery);
    if (n.hasPos) addf(out, ",\"lat\":%.5f,\"lon\":%.5f", n.lat / 1e7, n.lon / 1e7);
#if STATION
    const MeshNodeExtra &x = meshNodeExtraAt(i);
    addf(out, ",\"pkts\":%lu,\"role\":%u,\"via\":%u,\"mqtt\":%s", (unsigned long)x.packets, x.role, x.via,
         n.viaMqtt ? "true" : "false");
#endif
    out += '}';
    chunk(out);
  }
  out += ']';
  endChunks(out);
}

#if STATION
// ---- the station page's own data (traffic.h) ----

const char *resetName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    default: return "other";
  }
}

const char *fateName(Fate f) {
  switch (f) {
    case Fate::Pending: return "pending";
    case Fate::Relayed: return "relayed";
    case Fate::Covered: return "covered";
    case Fate::LastHop: return "lasthop";
    case Fate::ForUs: return "forus";
    case Fate::Elsewhere: return "elsewhere";
    default: return "dropped";
  }
}

// How the station itself is doing, its neighbours and the packet types
void apiStation() {
  const LoraDiag &d = loraDiag();
  const MeshStats &s = meshStats();
  uint32_t now = millis();
  uint8_t free = 0, slots = 0;
  meshQueueStatus(&free, &slots, nullptr);
  String out = "{";
  addKey(out, "built", __DATE__ " " __TIME__);
  out += ',';
  addKey(out, "reset", resetName());
  addf(out, ",\"role\":%u,\"nodeCap\":%d,\"queue\":%d,\"slots\":%d", settings.meshRole, MESH_NODE_CAP, slots - free, slots);
  addf(out, ",\"heap\":%lu,\"heapMin\":%lu,\"heapBlock\":%lu,\"chip\":%.0f", (unsigned long)ESP.getFreeHeap(),
       (unsigned long)ESP.getMinFreeHeap(), (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
       temperatureRead());
  addf(out, ",\"rssi\":%d", mode == NetMode::Home ? WiFi.RSSI() : 0);
  addf(out, ",\"radio\":{\"tcxo\":%s,\"floor\":%.0f,\"peak\":%.0f,\"crc\":%lu,\"rx\":%lu,\"dupes\":%lu,\"other\":%lu}",
       d.tcxo ? "true" : "false", d.rssiFloor, d.rssiPeak, (unsigned long)d.crcErrs, (unsigned long)s.rx,
       (unsigned long)s.rxDupe, (unsigned long)s.rxOther);
  // Newest packet of any kind, for "last heard": neighbours cover dupes and echoes too
  uint32_t quiet = UINT32_MAX;
  for (int i = 0; i < trafficNeighbourCount(); i++) quiet = min(quiet, now - trafficNeighbourAt(i).lastMs);
  if (trafficLogCount()) quiet = min(quiet, now - trafficLogAt(0).atMs);
  if (quiet == UINT32_MAX) out += ",\"quiet\":null";
  else addf(out, ",\"quiet\":%lu", (unsigned long)(quiet / 1000));
  out += ",\"types\":[";
  for (int i = 0; i < TT_COUNT; i++)
    addf(out, "%s[%lu,%lu]", i ? "," : "", (unsigned long)trafficTypeHeard(i), (unsigned long)trafficTypeSent(i));
  out += "],\"links\":[";
  for (int i = 0; i < trafficNeighbourCount(); i++) {
    const Neighbour &n = trafficNeighbourAt(i);
    addf(out, "%s{\"low\":%u,\"num\":%lu,\"heard\":%lu,\"echoes\":%lu,\"snr\":%.1f,\"rssi\":%.0f,\"ago\":%lu}", i ? "," : "",
         n.low, (unsigned long)n.num, (unsigned long)n.heard, (unsigned long)n.echoes, n.snr, n.rssi,
         (unsigned long)((now - n.lastMs) / 1000));
  }
  out += "]}";
  sendJson(out);
}

// The last packets, newest first
void apiPackets() {
  beginChunks();
  String out = "[";
  uint32_t now = millis();
  for (int i = 0; i < trafficLogCount(); i++) {
    const PacketLog &p = trafficLogAt(i);
    addf(out, "%s{\"id\":%lu,\"from\":%lu,\"to\":%lu,\"ago\":%lu,\"port\":%u,\"ch\":%d,\"hops\":%d,\"left\":%u,", i ? "," : "",
         (unsigned long)p.id, (unsigned long)p.from, (unsigned long)p.to, (unsigned long)((now - p.atMs) / 1000), p.port,
         p.channel, p.hops, p.hopLimit);
    addf(out, "\"via\":%u,\"len\":%u,\"copies\":%u,\"mqtt\":%s,\"rssi\":%d,\"snr\":%.1f,\"fate\":\"%s\"}", p.relayNode, p.len,
         p.copies, p.viaMqtt ? "true" : "false", p.rssi, p.snr, fateName(p.fate));
    chunk(out);
  }
  out += ']';
  endChunks(out);
}

// The log in 10-minute rows, oldest first, ending with the running one:
// [unix, secs, rx, dupes, echoes, bad, relayed, covered, dropped, own, busy, air, floor]
void apiTraffic() {
  uint32_t hours = constrain(server.arg("h").toInt(), 1, 168);
  uint32_t from = clockValid() ? (uint32_t)time(nullptr) - hours * 3600 : 0;
  beginChunks();
  String out = "[";
  int n = trafficBucketCount();
  bool first = true;
  for (int i = 0; i <= n; i++) {
    TrafficBucket b = i < n ? trafficBucketAt(i) : trafficNow();
    if (!b.slot || b.slot * TRAFFIC_BUCKET_S < from) continue;
    addf(out, "%s[%lu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d]", first ? "" : ",", (unsigned long)(b.slot * TRAFFIC_BUCKET_S),
         b.secs, b.rx, b.dupes, b.echoes, b.bad, b.relayed, b.covered, b.dropped, b.own, b.busy, b.air, b.floor);
    first = false;
    chunk(out);
  }
  out += ']';
  endChunks(out);
}

void apiRestart() {
  sendResult(true);
  restartAt = millis() + 1000;
}
#endif

// The 24 h log as CSV, oldest first. Times are unix (and UTC) when the clock
// is known, else minutes before now. Rows where the board was off are left out.
void apiHistoryCsv() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv", "");
  bool clock = clockValid();
  server.sendContent(clock ? "unix,utc,cell_v,usb,temp_c,humidity_pct,pressure_hpa\n"
                           : "minutes_ago,cell_v,usb,temp_c,humidity_pct,pressure_hpa\n");
  int n = historyCount();
  uint32_t newest = clock ? time(nullptr) - (HISTORY_PERIOD_MS - historyDueInMs()) / 1000 : 0;  // the newest sample
  String chunk;
  char row[96];
  for (int i = 0; i < n; i++) {
    const Sample &s = historyAt(i);
    if (s.flags & SAMPLE_GAP) continue;
    uint32_t ago = (n - 1 - i) * (HISTORY_PERIOD_MS / 1000);
    int k;
    if (clock) {
      time_t t = newest - ago;
      struct tm u;
      gmtime_r(&t, &u);
      k = snprintf(row, sizeof row, "%lu,%04d-%02d-%02d %02d:%02d,", (unsigned long)t, u.tm_year + 1900, u.tm_mon + 1,
                   u.tm_mday, u.tm_hour, u.tm_min);
    } else {
      k = snprintf(row, sizeof row, "%lu,", (unsigned long)(ago / 60));
    }
    snprintf(row + k, sizeof row - k, "%.3f,%d,%.1f,%.1f,%.1f\n", s.batteryMv / 1000.0f, s.flags & SAMPLE_USB ? 1 : 0,
             s.tempC10 / 10.0f, s.humidity10 / 10.0f, s.pressure10 / 10.0f);
    chunk += row;
    if (chunk.length() > 1200) {
      server.sendContent(chunk);
      chunk = "";
    }
  }
  if (chunk.length()) server.sendContent(chunk);
  server.sendContent("");
}

void apiSend() {
  String text = server.arg("text"), to = server.arg("to");
  uint32_t dest = MESH_BROADCAST;
  int channel = 0;
  if (to.c_str()[0] == '#') {  // "#2": everyone on channel 2
    channel = atoi(to.c_str() + 1);
  } else if (to.length()) {
    const MeshNode *n = meshFindNodeByName(to.c_str());
    if (!n) return sendResult(false, "Unknown node");
    dest = n->num;
  }
  bool ok = meshSendText(text.c_str(), dest, channel);
  sendResult(ok, ok ? "" : "The mesh is off, has no region, or is busy");
}

void apiConfig() {
  char channel[16], psk[48];
  meshChannel(channel, sizeof channel, psk, sizeof psk);
  String out = "{";
  addKey(out, "long", meshLongName());
  out += ',';
  addKey(out, "short", meshShortName());
  out += ',';
  addKey(out, "channel", channel);
  out += ',';
  addKey(out, "psk", psk);
  out += ',';
  addKey(out, "ssid", homeSsid);
  addf(out, ",\"region\":%u,\"preset\":%u,\"sharePos\":%u,\"alerts\":%u,\"meshOn\":%s,\"bluetooth\":%s", settings.region,
       settings.preset, settings.sharePos, settings.meshAlerts, settings.meshOn ? "true" : "false",
       settings.bluetooth ? "true" : "false");
  addf(out, ",\"freqSlot\":%u,\"hopLimit\":%u", settings.freqSlot, settings.hopLimit);
  addf(out, ",\"role\":%u", settings.meshRole);
  addf(out, ",\"wifiAlways\":%u,\"approxBits\":%u,\"station\":%s", settings.wifiAlways ? 1 : 0, approxBits(),
       STATION ? "true" : "false");
  addf(out, ",\"battery\":%u,\"fixedPos\":%u,\"lat\":%.7f,\"lon\":%.7f,\"alt\":%ld", settings.noBattery ? 1 : 0,
       settings.fixedPos ? 1 : 0, settings.fixedLat / 1e7, settings.fixedLon / 1e7, (long)settings.fixedAlt);
  out += ",\"channels\":";
  addChannels(out);
  out += ",\"regions\":[";
  for (int i = 0; i < mt::REGION_COUNT; i++) {
    if (i) out += ',';
    addStr(out, mt::REGIONS[i].name);
  }
  out += "],\"presets\":[";
  for (int i = 0; i < mt::PRESET_COUNT; i++) {
    if (i) out += ',';
    addStr(out, mt::PRESETS[i].name);
  }
  out += "]}";
  sendJson(out);
}

void apiSaveConfig() {
  if (!meshSetChannel(server.arg("channel").c_str(), server.arg("psk").c_str())) {
    return sendResult(false, "Channel key must be base64 of 1, 16 or 32 bytes; name up to 11 characters");
  }
  meshSetNames(server.arg("long").c_str(), server.arg("short").c_str());
  settings.region = constrain(server.arg("region").toInt(), 0, mt::REGION_COUNT - 1);
  settings.preset = constrain(server.arg("preset").toInt(), 0, mt::PRESET_COUNT - 1);
  settings.sharePos = constrain(server.arg("sharePos").toInt(), 0, (int)SHARE_EXACT);
  settings.meshAlerts = constrain(server.arg("alerts").toInt(), 0, (int)ALERT_OFF);
  settings.freqSlot = constrain(server.arg("freqSlot").toInt(), 0, 255);
  settings.hopLimit = constrain(server.arg("hopLimit").toInt(), 1, 7);
  settings.meshOn = server.arg("meshOn") == "1";
  settings.bluetooth = server.arg("bluetooth") == "1";
  if (server.hasArg("wifiAlways")) settings.wifiAlways = server.arg("wifiAlways") == "1";
  if (server.hasArg("role")) settings.meshRole = constrain(server.arg("role").toInt(), 0, (int)ROLE_ROUTER);
  // Added later: a page from older firmware doesn't send these, so keep them then
  if (server.hasArg("battery")) settings.noBattery = server.arg("battery") == "1";
  if (server.hasArg("fixedPos")) {
    double lat = server.arg("lat").toDouble(), lon = server.arg("lon").toDouble();
    if (fabs(lat) > 90 || fabs(lon) > 180) return sendResult(false, "Latitude -90..90, longitude -180..180");
    int32_t la = (int32_t)lround(lat * 1e7), lo = (int32_t)lround(lon * 1e7);
    int32_t alt = constrain(server.arg("alt").toInt(), -500, 9000);
    bool fixed = server.arg("fixedPos") == "1";
    bool changed = fixed != settings.fixedPos || la != settings.fixedLat || lo != settings.fixedLon || alt != settings.fixedAlt;
    settings.fixedPos = fixed;
    settings.fixedLat = la;
    settings.fixedLon = lo;
    settings.fixedAlt = alt;
    if (changed) meshPositionChanged();
  }
  settingsSave();
  meshApplySettings();
  bleApplySettings();
  netApplySettings();

  String ssid = server.arg("ssid"), pass = server.arg("pass");
  Preferences prefs;
  prefs.begin("wifi", false);
  prefs.putString("ssid", ssid);
  if (pass.length()) prefs.putString("pass", pass);
  prefs.end();
  strlcpy(homeSsid, ssid.c_str(), sizeof homeSsid);
  if (pass.length()) strlcpy(homePass, pass.c_str(), sizeof homePass);
  sendResult(true);
}

void apiImportChannels() {
  bool ok = meshImportChannelUrl(server.arg("url").c_str());
  sendResult(ok, ok ? "" : "Not a Meshtastic channel link (https://meshtastic.org/e/#...)");
}

void updateDone() {
  bool ok = !Update.hasError();
  server.send(ok ? 200 : 500, "text/plain", ok ? "OK" : Update.errorString());
  if (ok) restartAt = millis() + 1000;
  else updateProgress = -1;
}

void joinHome() {
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.begin(homeSsid, homePass);
  mode = NetMode::Joining;
  joinStarted = millis();
  strlcpy(address, "", sizeof address);
  Serial.printf("WiFi:    joining %s\n", homeSsid);
}

// Settings > WiFi: Always = on the home network unless the app has it
void applySettings() {
  applyPending = false;
  if (appOpen) return;  // the app decides while it's open; it re-applies on closing
  if (settings.wifiAlways && mode == NetMode::Off) {
    netStart(false);
  } else if (settings.wifiAlways && mode == NetMode::Hotspot) {
    netStart(false);  // back from the app's hotspot
  } else if (!settings.wifiAlways && mode != NetMode::Off) {
    netStop();
  }
}

void updateChunk() {
  HTTPUpload &u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    Serial.printf("WiFi:    firmware upload %s\n", u.filename.c_str());
    updateProgress = 0;
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    Update.write(u.buf, u.currentSize);
    updateProgress = min(99, (int)(u.totalSize * 100 / (2 * 1024 * 1024)));  // the size isn't known up front
  } else if (u.status == UPLOAD_FILE_END) {
    Update.end(true);
    updateProgress = 100;
    Serial.printf("WiFi:    firmware %s, %u bytes\n", Update.hasError() ? "failed" : "written", u.totalSize);
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    updateProgress = -1;
  }
}

void setupRoutes() {
  static bool done = false;
  if (done) return;
  done = true;
#if STATION
  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", STATION_PAGE); });
  server.on("/api/station", HTTP_GET, apiStation);
  server.on("/api/packets", HTTP_GET, apiPackets);
  server.on("/api/traffic", HTTP_GET, apiTraffic);
  server.on("/api/restart", HTTP_POST, apiRestart);
#else
  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", NET_PAGE); });
#endif
  server.on("/api/status", HTTP_GET, apiStatus);
  server.on("/api/messages", HTTP_GET, apiMessages);
  server.on("/api/nodes", HTTP_GET, apiNodes);
  server.on("/api/history.csv", HTTP_GET, apiHistoryCsv);
  server.on("/api/send", HTTP_POST, apiSend);
  server.on("/api/config", HTTP_GET, apiConfig);
  server.on("/api/config", HTTP_POST, apiSaveConfig);
  server.on("/api/channels", HTTP_POST, apiImportChannels);
  server.on("/update", HTTP_POST, updateDone, updateChunk);
  server.onNotFound([] { server.send(404, "text/plain", "Not found"); });
}

}  // namespace

void netStart(bool hotspot) {
  loadPrefs();
  setupRoutes();
  Serial.printf("WiFi:    %s\n", BUILD_TAG);
  WiFi.persistent(false);
  WiFi.setHostname("meshthingy");
  if (!hotspot && homeSsid[0]) {
    joinHome();
  } else if (!hotspot && !appOpen) {
    Serial.println("WiFi:    no home network saved, staying off");
    return;
  } else {
    startHotspot();
  }
  server.begin();
}

void netStop() {
  if (mode == NetMode::Off) return;
  server.stop();
  MDNS.end();
  WiFi.disconnect(true);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  mode = NetMode::Off;
  Serial.println("WiFi:    off");
}

void netService() {
  if (mode == NetMode::Off) return;
  if (mode == NetMode::Joining) {
    if (WiFi.status() == WL_CONNECTED) {
      mode = NetMode::Home;
      strlcpy(address, WiFi.localIP().toString().c_str(), sizeof address);
      MDNS.begin("meshthingy");
      MDNS.addService("http", "tcp", 80);
      configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
      Serial.printf("WiFi:    on %s at %s\n", homeSsid, address);
    } else if (appOpen && millis() - joinStarted > JOIN_TIMEOUT_MS) {
      Serial.printf("WiFi:    couldn't join %s\n", homeSsid);
      startHotspot();
    } else if (!appOpen && millis() - joinStarted > REJOIN_MS) {
      Serial.printf("WiFi:    %s not answering, trying again\n", homeSsid);
      WiFi.disconnect();
      joinHome();
    }
  } else if (mode == NetMode::Home && WiFi.status() != WL_CONNECTED) {
    mode = NetMode::Joining;  // it reconnects by itself
    joinStarted = millis();
  }
  if (mode == NetMode::Home && !clockSynced && time(nullptr) > VALID_TIME) {
    clockSynced = true;
    clockSetFromNet();
  }
  server.handleClient();
  if (applyPending) applySettings();
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) {
    meshSave();
    historySave();
#if STATION
    trafficSave();
#endif
    restartToLauncher();
  }
}

void netAppOpen(bool open) {
  appOpen = open;
  if (!open) applySettings();
}

void netApplySettings() {
  if (mode == NetMode::Off) applySettings();
  else applyPending = true;  // maybe from inside a web request: after it's answered
}

NetMode netMode() { return mode; }
const char *netSsid() { return mode == NetMode::Hotspot ? apSsid : homeSsid; }
const char *netHotspotPassword() { return apPass; }
const char *netAddress() { return address; }
bool netHasHome() { return homeSsid[0]; }
int netUpdateProgress() { return updateProgress; }
