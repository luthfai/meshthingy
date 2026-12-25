// Battery: charge level, 24 h voltage graph and power stats, plus the charging
// screen shown when plugging in USB switched the board on.
//
// Lever: CW / CCW = page, hold = back. Charging screen: push = turn on.
#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "clock.h"
#include "display.h"
#include "history.h"
#include "hw.h"
#include "input.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"

namespace {

constexpr uint32_t CHARGE_SCREEN_MS = 20000;  // charging screen blanks after this
constexpr uint32_t FILL_ANIM_MS = 1800;

// Big battery outline with the fill level; animates upwards while charging.
void drawBigBattery(int x, int y, int w, int h, const BatteryInfo &b) {
  oled.drawRFrame(x, y, w, h, 3);
  oled.drawRBox(x + w, y + h / 3, 4, h - 2 * (h / 3), 1);
  int inner = w - 6;
  int level = inner * b.percent / 100;
  if (b.state == ChargeState::Charging) {
    float t = (millis() % FILL_ANIM_MS) / (float)FILL_ANIM_MS;
    level += (int)((inner - level) * t);
  }
  if (level > 0) oled.drawBox(x + 3, y + 3, level, h - 6);

  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", b.percent);
  oled.setFont(FONT_TITLE);
  oled.setDrawColor(2);
  oled.drawStr(x + (w - oled.getStrWidth(pct)) / 2, y + h / 2 + 6, pct);
  oled.setDrawColor(1);
}

// The same standing up: terminal on top, filling from the bottom.
void drawBigBatteryTall(int x, int y, int w, int h, const BatteryInfo &b) {
  oled.drawRFrame(x, y, w, h, 3);
  oled.drawRBox(x + w / 3, y - 4, w - 2 * (w / 3), 4, 1);
  int inner = h - 6;
  int level = inner * b.percent / 100;
  if (b.state == ChargeState::Charging) {
    float t = (millis() % FILL_ANIM_MS) / (float)FILL_ANIM_MS;
    level += (int)((inner - level) * t);
  }
  if (level > 0) oled.drawBox(x + 3, y + 3 + inner - level, w - 6, level);

  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", b.percent);
  oled.setFont(FONT_TITLE);
  oled.setDrawColor(2);
  oled.drawStr(x + (w - oled.getStrWidth(pct)) / 2, y + h / 2 + 6, pct);
  oled.setDrawColor(1);
}

void drawChargeScreen(uint32_t pluggedMs) {
  const BatteryInfo &b = battery();
  oled.clearBuffer();

  struct tm now;
  char line[32];
  oled.setFont(FONT_SMALL);
  if (clockLocal(now)) {
    clockFormat(line, sizeof line, now, false);
    oled.drawStr(0, 7, line);
  }
  uint32_t m = pluggedMs / 60000;
  snprintf(line, sizeof line, "%luh%02lum", m / 60, m % 60);
  uiRight(128, 7, line);

  if (b.state == ChargeState::External) {  // no battery: Power off can only blank it
    oled.setFont(FONT_TITLE);
    uiCenter(32, "USB power");
    oled.setFont(FONT_SMALL);
    uiCenter(46, "Unplug to switch off");
    oled.setFont(FONT_TINY);
    snprintf(line, sizeof line, "%.2f V  -  push to turn on", b.vsys);
    uiCenter(63, line);
    uiSend();
    return;
  }
  drawBigBattery(22, 11, 80, 30, b);

  oled.setFont(FONT_BOLD);
  snprintf(line, sizeof line, b.state == ChargeState::Held ? "Holding at ~80%%" : "%s",
           chargeStateName(b.state));
  uiCenter(53, line);
  oled.setFont(FONT_TINY);
  snprintf(line, sizeof line, "%.2f V  -  push to turn on", b.cell);
  uiCenter(63, line);
  uiSend();
}

float batteryVoltsOf(const Sample &s) { return s.batteryMv / 1000.0f; }

}  // namespace

static bool chargeShown = false;
bool chargeScreenShown() { return chargeShown; }

void chargeMode() {
  DisplayLandscape landscape;
  struct Shown {  // cleared however the screen ends (the simulator unwinds it)
    Shown() { chargeShown = true; }
    ~Shown() { chargeShown = false; }
  } shown;
  Serial.println("Charge:  charging screen, push to turn on");
  powerHold(false);  // from now on, unplugging USB switches the board off
  powerScreenTimeout(CHARGE_SCREEN_MS);
  bool gpsWasOn = gpsPowered();
  if (settings.gpsMode != GPS_OFF) gpsPower(true);  // on USB power it may as well find the time

  uint32_t start = millis(), unpluggedAt = 0;
  while (true) {
    Event e = inputPoll();
    if (e == Event::Select || e == Event::Back) break;
    if (usbPresent()) {
      unpluggedAt = 0;
    } else if (!unpluggedAt) {
      unpluggedAt = millis();
    } else if (millis() - unpluggedAt > 1000) {
      break;  // still alive on battery: the lever is holding the latch, so turn on
    }
    drawChargeScreen(millis() - start);
    delay(40);
  }

  powerHold(true);
  powerScreenTimeout(0);
  gpsPower(gpsWasOn);
  uiSelect();
}

// Power use from the log (historyDrain): % per hour, mA and how long a full
// charge would last at that rate.
void drawUsage() {
  char l[5][32];
  Drain d;
  uiHeader("Usage");
  int w = uiW(), top = uiTop();
  bool tall = uiPortrait();
  if (!historyDrain(d)) {
    const char *text[] = {"Needs 30 min on battery  (plus 1.5 h to settle  after unplugging USB).",
                          historyWaitingForClock() ? "Saved log: waiting  for the clock."
                                                   : "Bluetooth on and off  are measured apart."};
    uiLines(text, 2, top + 9, uiH() - 7);
    return;
  }
  snprintf(l[0], 32, "%.1f%%/h", d.pctPerHour);
  snprintf(l[1], 32, "~%.0f mA", d.mA);
  oled.setFont(FONT_TITLE);
  if (tall) {
    uiCenter(top + 18, l[0]);
    uiCenter(top + 34, l[1]);
  } else {
    oled.drawStr(0, top + 14, l[0]);
    uiRight(w, top + 14, l[1]);
  }
  char hours[8], lasts[12];
  snprintf(hours, sizeof hours, d.hours < 10 ? "%.1f" : "%.0f", d.hours);
  if (d.pctPerHour > 0.05f) snprintf(lasts, sizeof lasts, "~%.0f h", 100 / d.pctPerHour);
  else snprintf(lasts, sizeof lasts, "> 2000 h");
  // The fit's error says how far to trust it: it shrinks as the stretch grows
  if (tall) {
    snprintf(l[2], 32, "+/-%.0f mA", d.mAErr);
    snprintf(l[3], 32, "Bluetooth %s", d.bluetooth ? "on" : "off");
    snprintf(l[4], 32, "over %s h", hours);
    const char *text[] = {l[2], l[3], l[4], "Full lasts", lasts};
    uiLines(text, 5, top + 50, uiH() - 7);
  } else {
    snprintf(l[2], 32, "+/-%.0f mA, BT %s, %s h", d.mAErr, d.bluetooth ? "on" : "off", hours);
    snprintf(l[3], 32, "Full lasts %s", lasts);
    const char *text[] = {l[2], l[3]};
    uiLines(text, 2, top + 28, uiH() - 7);
  }
}

void appBattery() {
  const int PAGES = 4;
  int page = 0;
  while (true) {
    switch (inputPoll()) {
      case Event::Back:
        return;
      case Event::Down:
        page = (page + 1) % PAGES;
        uiClick();
        break;
      case Event::Up:
        page = (page + PAGES - 1) % PAGES;
        uiClick();
        break;
      default:
        break;
    }

    const BatteryInfo &b = battery();
    char line[32];
    bool tall = uiPortrait();
    int w = uiW(), h = uiH();
    oled.clearBuffer();
    if (page == 0 && b.state == ChargeState::External) {  // Settings > Battery: None
      uiHeader("Battery");
      const char *text[] = {"No battery fitted", "(Settings > Battery)", "Powered by USB", line};
      snprintf(line, sizeof line, "out %.2f V", b.vsys);
      uiLines(text, 4, uiTop() + 10, h - 2);
    } else if (page == 0 && tall) {  // the battery standing up, the readings under it
      uiHeader("Battery");
      drawBigBatteryTall(14, 31, w - 28, 54, b);
      oled.setFont(FONT_BOLD);
      snprintf(line, sizeof line, "%s %.2f V", b.usb ? "USB" : "Cell", b.cell);
      uiCenter(98, line);
      oled.setFont(FONT_SMALL);
      snprintf(line, sizeof line, "out %.2f V", b.vsys);
      uiCenter(107, line);
      snprintf(line, sizeof line, "%s%s", chargeStateName(b.state), settings.chargeLimit && b.usb ? " (care)" : "");
      oled.setFont(FONT_BOLD);
      if ((int)oled.getStrWidth(line) > w) oled.setFont(FONT_SMALL);
      uiClip(line, w);
      uiCenter(119, line);
    } else if (page == 0) {
      uiHeader("Battery");
      drawBigBattery(4, 16, 64, 26, b);
      oled.setFont(FONT_BOLD);
      oled.drawStr(78, 24, b.usb ? "USB" : "Cell");
      oled.setFont(FONT_SMALL);
      snprintf(line, sizeof line, "%.2f V", b.cell);
      oled.drawStr(78, 34, line);
      snprintf(line, sizeof line, "out %.2f", b.vsys);
      oled.drawStr(78, 43, line);
      oled.setFont(FONT_BOLD);
      snprintf(line, sizeof line, "%s%s", chargeStateName(b.state),
               settings.chargeLimit && b.usb ? " (care)" : "");
      oled.drawStr(4, 56, line);
    } else if (page == 1) {
      uiHeader("Battery 24h");
      float values[60];
      historySeries(values, 60, 24 * 3600 * 1000UL, batteryVoltsOf);
      int top = uiTop(), gh = tall ? h - top - 22 : 42;
      uiGraph(0, top, w, gh, values, 60, "%.2fV");
      oled.setFont(FONT_TINY);
      int axisY = tall ? h - 16 : 63;
      oled.drawStr(0, axisY, "-24h");
      uiRight(w, axisY, "now");
      if (historyCount() < 2) {
        uiCenter(h - 1, "collecting...");
      } else if (tall) {
        oled.setFont(FONT_BOLD);
        snprintf(line, sizeof line, "%.2f V", b.cell);
        uiCenter(h - 2, line);
      }
    } else if (page == 2) {
      drawUsage();
    } else {
      const PowerStats &s = powerStats();
      uint32_t up = millis() / 1000;
      uiHeader("Power");
      char l[5][32];
      snprintf(l[0], 32, "Up %lu:%02lu:%02lu", up / 3600, up / 60 % 60, up % 60);
      snprintf(l[1], 32, "Asleep %lu%% of the time", up ? s.asleepMs / 10 / up : 0);
      snprintf(l[2], 32, "Wakes %lu, last: %s", s.wakes, wakeReasonName(s.lastWake));
      uint16_t off = AUTO_OFF_MIN[settings.autoOff];
      if (off) {
        snprintf(l[3], 32, "Auto off after %u min", off);
      } else {
        snprintf(l[3], 32, "Auto off: never");
      }
      snprintf(l[4], 32, "Charging %s%s", chargeEnabled() ? "allowed" : "paused",
               settings.chargeLimit ? ", care on" : "");
      const char *text[5] = {l[0], l[1], l[2], l[3], l[4]};
      uiLines(text, 5, uiTop() + 8, h - 7);
    }
    if (page != 1) uiDots(h - 1, PAGES, page);
    uiSend();
    delay(50);
  }
}
