// Renders the firmware's screens on the host: real UI code + real U8g2, with
// stubbed hardware and fake sensor data. Each scenario runs an app with a
// scripted lever sequence and dumps chosen frames as PBM files.
#include <Arduino.h>
#include <string>
#include <vector>
#include "apps.h"
#include "clock.h"
#include "display.h"
#include "history.h"
#include "hw.h"
#include "input.h"
#include "power.h"
#include "radio.h"
#include "sensors.h"
#include "settings.h"
#include <LittleFS.h>
LittleFSFS LittleFS;

// ---- Arduino ----
static uint32_t simTime = 1000;
SerialStub Serial;
EspStub ESP;
uint32_t millis() { return simTime; }
void delay(uint32_t ms) { simTime += ms; }
void delayMicroseconds(uint32_t) {}
void digitalWrite(int, int) {}
int digitalRead(int) { return HIGH; }
void pinMode(int, int) {}
void tone(int, unsigned) {}
void noTone(int) {}
long random(long lo, long hi) { return lo + rand() % (hi - lo); }
float temperatureRead() { return 41.0f; }

// ---- hardware stubs ----
static bool usb = false;
void hwBegin() {}
esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
bool beaconBoot(uint32_t &) { return false; }
#include "../../src/mesh/lora.h"
const LoraDiag &loraDiag() {
  static LoraDiag d = {true, 0, 41, 33, 2, 31, 3, -112, -115, -71};
  return d;
}
void beaconStart() {}
void hwDeepSleep(uint32_t, bool) {}
BootMode hwBootMode() { return BootMode::Lever; }
void powerHold(bool) {}
void chargeEnable(bool) {}
bool chargeEnabled() { return true; }
void beep(uint32_t, uint32_t ms) { simTime += ms; }
void vibrate(uint32_t ms) { simTime += ms; }
void setLed(bool) {}
bool usbPresent() { return usb; }
int usbPinMillivolts() { return usb ? 470 : 3104; }
float batteryVolts() { return 3.9f; }
void restartToLauncher() {}

static Readings R;
static bool gpsOn = true;
void sensorsBegin() {}
void sensorsUpdate() {}
const Readings &sensorsRead() { R.gpsOn = gpsOn; return R; }
void sensorsReport() {}
bool accelReadG(float &x, float &y, float &z) { x = R.ax; y = R.ay; z = R.az; return true; }
void i2cScan() {}
void gpsToggleRaw() {}
void gpsPower(bool on) { gpsOn = on; }
bool gpsPowered() { return gpsOn; }
bool gpsHasFix() { return R.gpsFix; }
bool gpsUtc(struct tm &utc) {
  utc = {};
  utc.tm_year = 126; utc.tm_mon = 9; utc.tm_mday = 27;
  utc.tm_hour = 7; utc.tm_min = 41; utc.tm_sec = 12;
  return true;
}
bool accelWakeArm(uint8_t) { return true; }
void accelWakeDisarm() {}
bool accelIntActive() { return false; }

static BatteryInfo B = {3.93f, 3.93f, 72, false, ChargeState::Battery};
static PowerStats PS = {3600 * 1000, 14, WakeReason::Motion, 3300 * 1000, 412, 97};
const char *sleepBlocker() { return nullptr; }
void cpuFast(bool) {}
void powerBegin() {}
void powerService() {}
void powerActivity() {}
void powerMotion(float, float, float) {}
void powerKeepAwake(bool) {}
void powerScreenTimeout(uint32_t) {}
void powerApplyBrightness() {}
const BatteryInfo &battery() { return B; }
float batterySoc(float v) { return constrain((v - 3.3f) / 0.9f * 100, 0.0f, 100.0f); }
void sensorsFastWeather(bool) {}
const char *chargeStateName(ChargeState s) {
  switch (s) {
    case ChargeState::Charging: return "Charging";
    case ChargeState::Full: return "Charged";
    case ChargeState::Held: return "Care hold";
    case ChargeState::External: return "USB power";
    default: return "On battery";
  }
}
void powerOff() {}
const PowerStats &powerStats() { return PS; }
const char *wakeReasonName(WakeReason) { return "motion"; }

bool radioBegin() { return true; }
bool radioOk() { return true; }
const char *radioVersion() { return "SX1261 V2D 2D02"; }

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
bool displayBegin() { return true; }
bool displayOk() { return true; }
void displayApplyFlip() {}


// ---- mesh, WiFi, Bluetooth: fake traffic ----
#include "ble.h"
#include "mesh.h"
#include "net.h"
static MeshNode simNodes[4];
static MeshMessage simMsgs[5];
static int simMsgCount = 5;
static MeshStats simStats = {214, 3, 41, 12, 2, 1, 9, 37, 0.8f, 4.6f};
static void simMeshInit() {
  const char *shorts[] = {"ALC", "BOB", "HILL", ""};
  const char *longs[] = {"Alice phone", "Bob T-Echo", "Ridge repeater", ""};
  for (int i = 0; i < 4; i++) {
    MeshNode &n = simNodes[i];
    n.num = 0x11110000 + i * 0x1111;
    strcpy(n.shortName, shorts[i]);
    strcpy(n.longName, longs[i]);
    n.hasUser = i < 3;
    n.heardMs = 1 + i;  // millis() - heardMs: minutes to hours
    n.snr = 6.5f - i * 4;
    n.rssi = -80 - i * 12;
    n.hops = i - 1;
    n.battery = i == 2 ? 101 : 80 - i * 20;
    n.voltage = 3.95f;
    n.hasPos = i == 0;
    n.lat = 250200000;
    n.lon = 1215180000;
  }
  const struct { uint32_t from, to; const char *text; MsgStatus st; bool unread; } msgs[] = {
      {0x11110000, MESH_BROADCAST, "Anyone up on the ridge tonight? Clear skies and the comet is out", MsgStatus::Received, true},
      {0xabcd1234, 0x11110000, "On my way", MsgStatus::Delivered, false},
      {0x11111111, 0xabcd1234, "ping from Bob, testing the new antenna", MsgStatus::Received, false},
      {0x11112222, MESH_BROADCAST, "Morning all, clear on Yangmingshan", MsgStatus::Received, false},
      {0xabcd1234, MESH_BROADCAST, "Hello mesh", MsgStatus::Relayed, false},
  };
  for (int i = 0; i < 5; i++) {
    MeshMessage &m = simMsgs[i];
    m.from = msgs[i].from;
    m.to = msgs[i].to;
    strcpy(m.text, msgs[i].text);
    m.status = msgs[i].st;
    m.unread = msgs[i].unread;
    m.atMs = 1 + i * 600000;
    m.snr = 4.5f;
    m.hops = 1;
    m.channel = i == 3 ? 1 : 0;
  }
}
void meshBegin() {}
void phoneBegin() {}  // the phone protocol has its own host test (phontest)
void meshApplySettings() {}
void meshService() {}
bool meshActive() { return true; }
bool meshOwnPosition(double &lat, double &lng, float &alt, bool *manual) {
  if (settings.fixedPos && (settings.fixedLat || settings.fixedLon)) {
    lat = settings.fixedLat / 1e7, lng = settings.fixedLon / 1e7, alt = settings.fixedAlt;
    if (manual) *manual = true;
    return true;
  }
  if (!R.gpsFix) return false;
  lat = R.lat, lng = R.lng, alt = R.altM;
  if (manual) *manual = false;
  return true;
}
void meshPositionChanged() {}
uint32_t meshNodeNum() { return 0xabcd1234; }
const char *meshShortName() { return "1234"; }
const char *meshLongName() { return "meshthingy 1234"; }
bool meshSendText(const char *, uint32_t, int) { return true; }
static const char *simChannels[] = {"MediumFast", "MeshTW", "SignalTest", "Emergency!"};
int meshChannelCount() { return 4; }
const char *meshChannelName(int i) { return simChannels[i]; }
int meshNodeCount() { return 4; }
const MeshNode &meshNodeAt(int i) { return simNodes[i]; }
const MeshNode *meshFindNode(uint32_t num) {
  for (auto &n : simNodes)
    if (n.num == num) return &n;
  return nullptr;
}
const char *meshNodeName(uint32_t num, char *buf, size_t len) {
  const MeshNode *n = meshFindNode(num);
  if (num == 0xabcd1234) strlcpy(buf, "You", len);
  else if (num == MESH_BROADCAST) strlcpy(buf, "All", len);
  else if (n && n->hasUser) strlcpy(buf, n->shortName, len);
  else snprintf(buf, len, "!%04x", num & 0xFFFF);
  return buf;
}
int meshMessageCount() { return simMsgCount; }
const MeshMessage &meshMessageAt(int i) { return simMsgs[i]; }
int meshUnread() {
  int n = 0;
  for (int i = 0; i < simMsgCount; i++) n += simMsgs[i].unread;
  return n;
}
void meshMarkRead(int) {}
const MeshStats &meshStats() { return simStats; }
const char *meshStatus() { return "Listening"; }
float meshFrequency() { return 920.125f; }
const char *meshPresetName() { return "MediumFast"; }
const char *meshRegionName() { return "TW"; }
void bleBegin() {}
void bleApplySettings() {}
bool bluetoothOn() { return true; }
bool bleConnected() { return true; }
uint32_t blePin() { return 482913; }
static NetMode simNet = NetMode::Hotspot;
void netStart(bool hotspot) { simNet = hotspot ? NetMode::Hotspot : NetMode::Home; }
void netStop() {}
void netService() {}
void netAppOpen(bool) {}
void netApplySettings() {}
NetMode netMode() { return simNet; }
const char *netSsid() { return simNet == NetMode::Hotspot ? "meshthingy-1234" : "HomeNet"; }
const char *netHotspotPassword() { return "k7mpq3xa"; }
const char *netAddress() { return simNet == NetMode::Hotspot ? "192.168.4.1" : "192.168.1.57"; }
bool netHasHome() { return true; }
int netUpdateProgress() { return -1; }
bool pcConnected() { return false; }

void appFluid() {}
void appBadApple() {}

// ---- scripted input + frame capture ----
struct Done {};
static std::vector<std::string> script;
static size_t pc = 0;
static std::string pending;
static int waits = 0;
static std::string outDir;

void inputBegin() {}
LeverState inputRaw() { return {false, false, false}; }
void inputIgnoreUntilReleased() {}
Event inputPoll() {
  simTime += 1;
  displayOrientService();  // as powerService() does
  if (!pending.empty()) return Event::None;
  if (waits > 0) {
    waits--;
    return Event::None;
  }
  if (pc >= script.size()) throw Done{};
  std::string t = script[pc++];
  if (t == "D") return Event::Down;
  if (t == "U") return Event::Up;
  if (t == "S") return Event::Select;
  if (t == "B") return Event::Back;
  if (t == "H") R.humidity += 9;  // breath on the BME280
  if (t == "P") R.ax = -0.98f, R.ay = 0.05f, R.az = 0.15f;  // held turned clockwise
  if (t == "L") R.ax = 0.02f, R.ay = 0.97f, R.az = 0.2f;   // held upright, landscape
  if (t[0] == 'W') waits = atoi(t.c_str() + 1);
  if (t[0] == 'C') pending = t.substr(2);
  return Event::None;
}

void simFrame(const uint8_t *buf) {
  if (pending.empty()) return;
  std::string path = outDir + "/" + pending + ".pbm";
  FILE *f = fopen(path.c_str(), "w");
  auto px = [&](int x, int y) { return buf[(y / 8) * 128 + x] >> (y % 8) & 1 ? '1' : '0'; };
  if (oled.getDisplayHeight() > oled.getDisplayWidth()) {
    // Portrait (U8G2_R3): view (x, y) is panel (y, 63 - x); saved as seen
    fprintf(f, "P1\n64 128\n");
    for (int y = 0; y < 128; y++) {
      for (int x = 0; x < 64; x++) fputc(px(y, 63 - x), f);
      fputc('\n', f);
    }
  } else {
    fprintf(f, "P1\n128 64\n");
    for (int y = 0; y < 64; y++) {
      for (int x = 0; x < 128; x++) fputc(px(x, y), f);
      fputc('\n', f);
    }
  }
  fclose(f);
  pending.clear();
}

static void run(std::vector<std::string> s, void (*fn)()) {
  script = s;
  pc = 0;
  pending.clear();
  waits = 0;
  try {
    fn();
    for (size_t was = SIZE_MAX; pc < script.size() && pc != was;) {  // apps that returned early (Back in script)
      was = pc;
      fn();
    }
  } catch (Done &) {
  }
}

void loop();
static void launcher();

// The birthday today (the host's clock): the greeting, then the cake:
// singing, blowing (H = breath), out, wishes. prefix = "tall_" for portrait.
void birthdayForget();
static void birthdayScenes(const std::string &p) {
  delay(1500);
  run({"C:" + p + "bday_none"}, birthdayService);  // not yet the day: nothing

  struct tm now;
  clockLocal(now);
  settings.bdayMonth = now.tm_mon + 1;
  settings.bdayDay = now.tm_mday;
  float rh = R.humidity;
  birthdayForget();
  delay(1500);  // it checks once a second
  run({"C:" + p + "bday_popup", "S", "W40", "C:" + p + "bday_sing", "W700", "C:" + p + "bday_blow", "H", "W3",
       "C:" + p + "bday_out", "W130", "C:" + p + "bday_wish", "S", "W2", "C:" + p + "bday_wish2", "B"},
      birthdayService);
  R.humidity = rh;
  displayAllowPortrait(!p.empty());
  run({"U", "U", "U", "W40", "C:" + p + "launcher_bday"}, launcher);
  settings.bdayMonth = 0;
  settings.bdayDay = 1;
}

static void launcher() {
  while (true) loop();
}

int main(int argc, char **argv) {
  outDir = argc > 1 ? argv[1] : ".";
  setenv("TZ", "UTC0", 1);
  oled.setFontMode(1);  // as displayBegin() does
  settings.tzMinutes = 7 * 60;

  // Fake readings, then 24 h of history with daily swings
  R = {};
  R.bmeOk = true;
  R.accelOk = true;
  R.gpsChars = 182334; R.gpsSentences = 9120; R.gpsBad = 3; R.gpsPps = 3540; R.gpsSats = 9;
  R.gpsFix = true; R.lat = 25.0330; R.lng = 121.5654; R.altM = 38;
  R.speedKmh = 4.6f; R.courseDeg = 312; R.hdop = 0.9f; R.speedOk = R.courseOk = true;
  R.fixAgeMs = 420; R.gpsTimeOk = true; R.hour = 7; R.minute = 41; R.second = 12;
  for (int i = 0; i < HISTORY_LEN; i++) {
    float t = i / (float)HISTORY_LEN * 2 * PI;
    R.tempC = 27 + 4 * sinf(t - 1);
    R.humidity = 65 - 15 * sinf(t - 1);
    R.pressureHpa = 1009 + 2 * sinf(2 * t) - i * 0.004f;
    B.cell = 4.1f - i * 0.0006f;
    historyService();
    simTime += HISTORY_PERIOD_MS;
  }
  R.tempC = 28.4f; R.humidity = 58; R.pressureHpa = 1006.3f;
  R.ax = 0.06f; R.ay = -0.11f; R.az = 0.99f;
  B.cell = 3.93f;

  run({"C:clock_notime"}, appClock);
  clockService();
  run({"C:launcher0"}, launcher);
  run({"D", "W2", "C:launcher_anim", "W40", "C:launcher1"}, launcher);
  run({"C:clock_digital", "S", "C:clock_analog", "S"}, appClock);
  run({"C:weather0", "D", "C:weather1", "D", "C:weather2", "D", "C:weather3", "D", "C:weather4"}, appWeather);
  run({"C:gps0", "D", "C:gps1", "D", "C:gps2", "D", "C:gps3", "D", "C:gps4"}, appGps);
  run({"C:level0", "D", "C:level1", "D", "W5", "C:level2"}, appLevel);
  R.ax = 0.34f; R.ay = 0.93f; R.az = 0.05f;  // on an edge, tilted
  run({"D", "W30", "C:level_angle"}, appLevel);
  R.ax = 0.06f; R.ay = -0.11f; R.az = 0.99f;
  run({"C:timer_idle", "S", "W100", "C:timer_running", "S", "C:timer_paused"}, appTimer);
  run({"S", "W300", "D", "W200", "D", "W50", "C:stopwatch"}, appStopwatch);
  run({"C:battery0", "D", "C:battery1", "D", "C:battery_usage", "D", "C:battery2"}, appBattery);
  usb = true;
  B = {4.31f, 4.08f, 81, true, ChargeState::Charging};
  run({"W10", "C:charging"}, chargeMode);
  usb = false;
  B = {3.93f, 3.93f, 72, false, ChargeState::Battery};
  run({"C:settings0", "D", "D", "D", "D", "W10", "C:settings1", "U", "U", "U", "S", "D", "C:settings_edit"}, appSettings);
  run({"C:system0", "D", "C:system1", "D", "C:system2", "D", "C:system3", "D", "C:system4", "D", "C:system5"}, appSystem);
  run({"U", "S", "C:confirm", "B", "B"}, appSettings);
  simMeshInit();
  simTime = 3 * 3600 * 1000;
  run({"C:mesh0", "S", "C:mesh_msgs", "S", "W2", "C:mesh_msg", "B", "B"}, appMesh);
  run({"D", "S", "C:mesh_channels", "D", "S", "C:mesh_compose_tw", "B", "B", "B"}, appMesh);
  run({"D", "S", "S", "C:mesh_compose", "U", "S", "W2", "C:mesh_kbd", "S", "S", "D", "S", "D", "D", "S", "W2", "C:mesh_kbd2"}, appMesh);
  run({"D", "D", "S", "C:mesh_nodes", "S", "W2", "C:mesh_node", "B", "B"}, appMesh);
  run({"U", "U", "S", "W2", "C:mesh_status", "S", "W2", "C:mesh_radio"}, appMesh);
  run({"U", "W2", "C:mesh_beacon", "S", "W2", "C:mesh_beacon_confirm", "B", "B"}, appMesh);
  run({"W2", "C:wifi_hotspot", "S", "W2", "C:wifi_home"}, appWifi);
  settings.region = 10;  // TW
  settings.preset = 5;   // MediumFast
  settings.freqSlot = 1;
  run({"C:settings_mesh0", "U", "U", "U", "U", "U", "U", "U", "U", "U", "U", "U", "U", "U", "W10", "C:settings_mesh1", "U", "S", "D", "C:settings_mesh2"}, appSettings);
  // A stationary node: no battery, the fixed position
  settings.noBattery = true;
  settings.fixedPos = true;
  settings.fixedLat = 250330000, settings.fixedLon = 1215654000;
  usb = true;
  B = {4.38f, 4.38f, 100, true, ChargeState::External};
  run({"U", "U", "U", "U", "U", "U", "U", "U", "U", "W10", "C:station_settings_pos", "U", "U", "U", "U", "U", "U", "W10", "C:station_settings_batt"}, appSettings);
  run({"C:station_battery"}, appBattery);
  run({"W10", "C:station_charging"}, chargeMode);
  run({"C:station_clock"}, appClock);
  run({"C:station_launcher"}, launcher);
  run({"D", "D", "S", "S", "W2", "C:station_node", "B", "B"}, appMesh);
  settings.noBattery = settings.fixedPos = false;
  settings.fixedLat = settings.fixedLon = 0;
  usb = false;
  B = {3.93f, 3.93f, 72, false, ChargeState::Battery};
  uiToast("Home saved");
  run({"U", "U", "U", "U", "W10", "C:settings_beacon", "S", "D", "C:settings_beacon_edit", "S", "D", "S", "U", "C:settings_beacon_gps", "B"}, appSettings);
  run({"C:toast"}, appGps);
  R.gpsFix = false;
  run({"C:gps_search"}, appGps);
  R.gpsFix = true;

  // ---- portrait (Settings > Rotation), captures named tall_* ----
  settings.orientation = ORIENT_PORTRAIT;
  displayAllowPortrait(true);
  run({"C:tall_launcher0", "D", "W2", "C:tall_launcher_anim", "W40", "C:tall_launcher1"}, launcher);
  displayAllowPortrait(true);
  run({"C:tall_mesh0", "S", "C:tall_mesh_msgs", "S", "W2", "C:tall_mesh_msg", "B", "D", "D", "D", "S", "W2", "C:tall_mesh_msg2", "B", "B"}, appMesh);
  run({"D", "S", "C:tall_mesh_channels", "D", "S", "C:tall_mesh_compose_tw", "B", "B", "B"}, appMesh);
  run({"D", "S", "S", "C:tall_mesh_compose", "U", "S", "W2", "C:tall_mesh_kbd", "S", "S", "D", "S", "D", "D", "S", "W2", "C:tall_mesh_kbd2"}, appMesh);
  run({"D", "D", "S", "C:tall_mesh_nodes", "S", "W2", "C:tall_mesh_node", "B", "B"}, appMesh);
  run({"U", "U", "S", "W2", "C:tall_mesh_status", "S", "W2", "C:tall_mesh_radio"}, appMesh);
  run({"U", "W2", "C:tall_mesh_beacon", "S", "W2", "C:tall_mesh_beacon_confirm", "B", "B"}, appMesh);
  run({"W2", "C:tall_wifi_hotspot", "S", "W2", "C:tall_wifi_home"}, appWifi);
  run({"C:tall_settings0", "D", "D", "D", "D", "W10", "C:tall_settings1", "U", "U", "U", "S", "D", "C:tall_settings_edit"}, appSettings);
  run({"D", "D", "D", "D", "D", "D", "D", "D", "D", "D", "D", "D", "W10", "C:tall_settings_rotation", "B"}, appSettings);
  run({"U", "S", "C:tall_confirm", "B", "B"}, appSettings);
  run({"C:tall_system0", "D", "C:tall_system1", "D", "C:tall_system2", "D", "C:tall_system3", "D", "C:tall_system4", "D", "C:tall_system5"}, appSystem);
  uiToast("ALC: Anyone on the roof tonight?", 4000);
  run({"C:tall_toast"}, appSystem);
  simTime += 5000;  // let the toast go
  run({"C:tall_clock_digital", "S", "C:tall_clock_analog", "S"}, appClock);
  run({"C:tall_weather0", "D", "C:tall_weather1", "D", "C:tall_weather2", "D", "C:tall_weather3", "D", "C:tall_weather4"}, appWeather);
  run({"C:tall_gps0", "D", "C:tall_gps1", "D", "C:tall_gps2", "D", "C:tall_gps3", "D", "C:tall_gps4"}, appGps);
  R.gpsFix = false;
  run({"D", "D", "C:tall_gps_search"}, appGps);
  R.gpsFix = true;
  // The landscape run left the timer paused and the stopwatch running with two laps
  run({"W2", "C:tall_timer_paused", "D", "C:tall_timer_idle", "S", "W100", "C:tall_timer_running", "S"}, appTimer);
  run({"S", "D", "S", "W300", "D", "W200", "D", "W50", "C:tall_stopwatch"}, appStopwatch);
  run({"C:tall_battery0", "D", "C:tall_battery1", "D", "C:tall_battery_usage", "D", "C:tall_battery2"}, appBattery);
#if __has_include("../../src/apps/cat_assets.h")
  run({"W5", "C:tall_cat", "S", "W3", "C:tall_cat_quiet"}, appCat);
#endif
  birthdayScenes("tall_");
  settings.orientation = ORIENT_LANDSCAPE;
  displayAllowPortrait(false);
#if __has_include("../../src/apps/cat_assets.h")
  run({"W5", "C:cat", "W7", "C:cat2", "S", "W3", "C:cat_quiet"}, appCat);
#endif
  birthdayScenes("");
  settings.orientation = ORIENT_PORTRAIT;
  displayAllowPortrait(true);

  // ---- auto: turn the board and the screen follows ----
  settings.orientation = ORIENT_AUTO;
  displayAllowPortrait(true);
  // (Settings redraws every frame; just turned = not yet, 0.4 s steady = turned)
  run({"L", "W30", "C:auto_landscape", "P", "W2", "C:auto_turning", "W40", "C:tall_auto_portrait", "L", "W40", "C:auto_back"}, appSettings);
  // A screen without a portrait layout stays landscape, held either way
  displayAllowPortrait(false);
  run({"P", "W40", "C:auto_not_allowed"}, appClock);
  return 0;
}
