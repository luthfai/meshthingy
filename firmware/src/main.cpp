// meshthingy launcher
//
// Lever: CW / CCW = move, push = open, hold 0.6 s = back, hold 3 s = power off.
// Apps live in src/apps/. Serial (USB, 115200) prints boot diagnostics.

#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "beacon.h"
#include "ble.h"
#include "clock.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "mesh.h"
#include "net.h"
#include "phone.h"
#include "power.h"
#include "radio.h"
#include "sensors.h"
#include "settings.h"
#include "history.h"

struct App {
  const char *name;
  const Icon *icon;
  void (*run)();
  bool portrait;  // has a portrait layout (Settings > Rotation); the others stay landscape
  bool (*shown)();  // nullptr = always in the list
};

static const App APPS[] = {
#if STATION  // the stationary node (env:station): the mesh, and a few things to glance at
    {"Mesh", &ICON_MESH, appMesh, true},
    {"Clock", &ICON_CLOCK, appClock, true},
    {"Weather", &ICON_WEATHER, appWeather, true},
    {"WiFi", &ICON_WIFI, appWifi, true},
    {"Settings", &ICON_SETTINGS, appSettings, true},
    {"System", &ICON_SYSTEM, appSystem, true},
#else
    {"Birthday", &ICON_CAKE, appBirthday, true, birthdayToday},  // only on the day, first
    {"Mesh", &ICON_MESH, appMesh, true},
    {"Clock", &ICON_CLOCK, appClock, true},
    {"Weather", &ICON_WEATHER, appWeather, true},
    {"GPS", &ICON_GPS, appGps, true},
    {"Level", &ICON_LEVEL, appLevel, false},
    {"Timer", &ICON_TIMER, appTimer, true},
    {"Stopwatch", &ICON_STOPWATCH, appStopwatch, true},
    {"Fluid", &ICON_FLUID, appFluid, false},
#if __has_include("apps/cat_assets.h")  // made locally, see tools/cat_assets.py
    {"Silly cat", &ICON_CAT, appCat, true},
#endif
    {"WiFi", &ICON_WIFI, appWifi, true},
    {"Battery", &ICON_BATTERY, appBattery, true},
    {"Settings", &ICON_SETTINGS, appSettings, true},
    {"System", &ICON_SYSTEM, appSystem, true},
    {"Power off", &ICON_POWER, powerOff, true},
#endif
};
static const int ALL_APPS = sizeof(APPS) / sizeof(APPS[0]);
// The apps in the list right now (indexes into APPS)
static int listed[ALL_APPS];
static int APP_COUNT = 0;

// Rebuilds the list; returns how many entries it gained (the cake on the day).
static int refreshList() {
  int before = APP_COUNT;
  APP_COUNT = 0;
  for (int i = 0; i < ALL_APPS; i++) {
    if (!APPS[i].shown || APPS[i].shown()) listed[APP_COUNT++] = i;
  }
  return before ? APP_COUNT - before : 0;
}
static const int SPACING = 42;       // px between icon centres
static const int SPACING_TALL = 38;  // the same, top to bottom in portrait

// The selection keeps counting past the ends (the carousel wraps); `pos`
// chases it for the slide animation.
static int target = 0;
static float pos = 0;

static int wrap(int i) { return ((i % APP_COUNT) + APP_COUNT) % APP_COUNT; }
static const App &appAt(int i) { return APPS[listed[wrap(i)]]; }

static void drawLauncher() {
  oled.clearBuffer();

  // Status bar: clock (or name) on the left, battery on the right
  char left[12];
  struct tm now;
  if (clockLocal(now)) {
    clockFormat(left, sizeof left, now, false);
  } else {
    strcpy(left, "meshthingy");
  }
  uiHeader(left);
  bool tall = uiPortrait();
  int w = uiW(), h = uiH(), top = uiTop();

  // Icons slide left / right, or up / down in portrait (the way the lever moves)
  if (tall) oled.setClipWindow(0, top, w, h - 14);
  for (int k = -2; k <= 2; k++) {
    int i = (int)floorf(pos) + k;
    float d = i - pos;  // distance from the centre, in slots
    float ad = fabsf(d);
    if (ad > 1.6f) continue;
    int size = 16 + (int)(16 * max(0.0f, 1.0f - ad) + 0.5f);
    int cx, cy;
    if (tall) {
      cx = w / 2 - 2;
      cy = 67 + (int)lroundf(d * SPACING_TALL);
    } else {
      cx = 64 + (int)lroundf(d * SPACING);
      cy = 30 - (int)(2 * max(0.0f, 1.0f - ad));
    }
    uiIcon(cx - size / 2, cy - size / 2, *appAt(i).icon, size);
  }
  oled.setMaxClipWindow();

  // Arrows hint that it scrolls
  if (tall) {
    oled.drawTriangle(w / 2 - 2, top + 1, w / 2 - 5, top + 4, w / 2 + 1, top + 4);
    oled.drawTriangle(w / 2 - 2, h - 15, w / 2 - 5, h - 18, w / 2 + 1, h - 18);
    // Page dots down the right edge
    int y = (top + h - 14) / 2 - (APP_COUNT - 1) * 3;
    for (int i = 0; i < APP_COUNT; i++, y += 6) {
      if (i == wrap(target)) oled.drawBox(w - 3, y - 1, 3, 3);
      else oled.drawPixel(w - 2, y);
    }
  } else {
    oled.drawTriangle(1, 30, 4, 27, 4, 33);
    oled.drawTriangle(126, 30, 123, 27, 123, 33);
  }

  oled.setFont(FONT_BOLD);
  uiCenter(tall ? h - 3 : 56, appAt(target).name);
  if (!tall) uiDots(62, APP_COUNT, wrap(target));
  uiSend();
}

// Expands a frame from the icon to the full screen before an app opens.
static void openAnimation() {
  int sw = uiW(), sh = uiH();
  for (int step = 1; step <= 4; step++) {
    int w = 32 + (sw - 32) * step / 4;
    int h = 32 + (sh - 32) * step / 4;
    oled.clearBuffer();
    oled.drawRFrame(sw / 2 - w / 2, sh / 2 - h / 2, w, h, 4);
    oled.sendBuffer();
  }
}

static void splash() {
  // A few mesh nodes linking up, then the name
  static const uint8_t nodes[][2] = {{14, 40}, {36, 14}, {64, 46}, {92, 12}, {114, 38}, {64, 24}};
  static const uint8_t links[][2] = {{0, 1}, {1, 5}, {0, 2}, {5, 2}, {5, 3}, {2, 4}, {3, 4}, {1, 3}};
  const int frames = 10;
  for (int f = 1; f <= frames; f++) {
    oled.clearBuffer();
    for (int i = 0; i < 8; i++) {
      float t = constrain(f * 1.6f / frames - i * 0.08f, 0.0f, 1.0f);
      if (t <= 0) continue;
      const uint8_t *a = nodes[links[i][0]], *b = nodes[links[i][1]];
      oled.drawLine(a[0], a[1], a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t);
    }
    for (auto &n : nodes) {
      oled.setDrawColor(0);
      oled.drawDisc(n[0], n[1], 4);
      oled.setDrawColor(1);
      oled.drawCircle(n[0], n[1], 3);
    }
    if (f == frames) {
      oled.setDrawColor(0);
      oled.drawBox(14, 52, 100, 12);
      oled.setDrawColor(1);
      oled.setFont(FONT_TITLE);
      uiCenter(63, "meshthingy");
    }
    oled.sendBuffer();
    delay(f == frames ? 500 : 30);
  }
}

static void startupSound() {
  setLed(true);
  if (settings.sound) {
    beep(BUZZER_HZ / 2, 60);
    beep(BUZZER_HZ * 3 / 4, 60);
    beep(BUZZER_HZ, 90);
  }
  if (settings.haptics) vibrate(40);
  setLed(false);
}

void setup() {
  hwBegin();
  cpuFast(false);  // 80 MHz: a third of the awake current at 240 (see hw.h)
  Serial.begin(115200);
  settingsLoad();

  // Beacon mode: a timer wake runs the screenless beacon window and deep-sleeps
  // again (no return); a lever / USB wake leaves beacon mode and boots the UI.
  uint32_t beaconsSent = 0;
  bool beaconExit = beaconBoot(beaconsSent);

  inputBegin();
  sensorsBegin();
  radioBegin();
  displayBegin();
  powerBegin();
  meshBegin();
  historyBegin();  // after meshBegin(): LittleFS is mounted
  bleBegin();
  phoneBegin();
  netApplySettings();  // Settings > WiFi: Always joins the home network now
  Serial.printf("PSRAM %u KB free, heap %u KB free\n", ESP.getFreePsram() / 1024, ESP.getFreeHeap() / 1024);

  if (hwBootMode() == BootMode::Usb && !settings.noBattery) {
    // Switched on by plugging in: show the charge until the lever turns it on.
    // Without a battery (a stationary node) power coming back means: run.
    chargeMode();
  }
  splash();
  if (hwBootMode() != BootMode::Restart) startupSound();
  if (beaconExit) {
    inputIgnoreUntilReleased();  // the push that woke it
    char toast[28];
    snprintf(toast, sizeof toast, "Beacon off, %lu sent", (unsigned long)beaconsSent);
    uiToast(toast, 3000);
  }
  displayAllowPortrait(true);  // the launcher has a portrait layout; splash and charging don't
  powerActivity();
}

void loop() {
  static uint32_t lastDraw = 0;
  static bool drawnTall = false;
  if (int gained = refreshList()) {  // the cake came (or went): keep the same app picked
    target += gained;
    pos += gained;
  }
  bool animating = fabsf(pos - target) > 0.01f;
  // Every 500 ms keeps the clock and battery fresh; at once when the screen turns
  bool redraw = animating || millis() - lastDraw > 500 || uiPortrait() != drawnTall;

  switch (inputPoll()) {
    case Event::Down:
      target++;
      uiClick();
      redraw = true;
      break;
    case Event::Up:
      target--;
      uiClick();
      redraw = true;
      break;
    case Event::Select: {
      const App &app = appAt(target);
      uiSelect();
      displayAllowPortrait(app.portrait);
      openAnimation();
      app.run();
      displayAllowPortrait(true);
      uiBack();
      // Re-centre the counters so they don't grow without bound
      target = wrap(target);
      pos = target;
      redraw = true;
      break;
    }
    default:
      break;
  }

  if (animating) {
    pos += (target - pos) * 0.35f;
    if (fabsf(pos - target) < 0.02f) pos = target;
  }
  if (redraw) {
    drawLauncher();
    lastDraw = millis();
    drawnTall = uiPortrait();
  }
  setLed(millis() % 3000 < 30);  // heartbeat
  delay(animating ? 10 : 20);
}
