// Watch face: digital or analog, with date, temperature and battery. The time
// comes from the GPS (see clock.cpp); set the offset in Settings > Time zone.
//
// Lever: push = switch face, hold = back.
#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "clock.h"
#include "display.h"
#include "input.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"

namespace {

const char *const DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const char *const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// Portrait: temperature and humidity, then the battery, centred.
void drawFooterTall(const Readings &r) {
  char line[24];
  int w = uiW(), h = uiH();
  oled.setFont(FONT_SMALL);
  if (r.bmeOk) {
    snprintf(line, sizeof line, "%.1f", r.tempC);
    int tw = oled.getStrWidth(line);
    snprintf(line, sizeof line, "%.0f%%", r.humidity);
    int x = (w - tw - 10 - oled.getStrWidth(line) - 4) / 2;
    snprintf(line, sizeof line, "%.1f", r.tempC);
    oled.drawStr(x, h - 12, line);
    uiDegree(x + tw + 1, h - 19);
    oled.drawStr(x + tw + 5, h - 12, "C");
    snprintf(line, sizeof line, "%.0f%%", r.humidity);
    oled.drawStr(x + tw + 14, h - 12, line);
  }
  const BatteryInfo &b = battery();
  uiBatteryLabel(line, sizeof line);
  int lw = oled.getStrWidth(line), x = (w - lw - 16) / 2;
  oled.drawStr(x, h - 1, line);
  uiBattery(x + lw + 3, h - 7, b.percent, b.state == ChargeState::Charging);
}

void drawFooter(const Readings &r, int y) {
  if (uiPortrait()) {
    drawFooterTall(r);
    return;
  }
  char line[24];
  oled.setFont(FONT_SMALL);
  if (r.bmeOk) {
    snprintf(line, sizeof line, "%.1f", r.tempC);
    oled.drawStr(0, y, line);
    int x = oled.getStrWidth(line) + 1;
    uiDegree(x, y - 7);
    oled.drawStr(x + 4, y, "C");
    snprintf(line, sizeof line, "%.0f%%", r.humidity);
    oled.drawStr(x + 14, y, line);
  }
  const BatteryInfo &b = battery();
  uiBatteryLabel(line, sizeof line);
  uiBattery(128 - 13, y - 6, b.percent, b.state == ChargeState::Charging);
  uiRight(128 - 16, y, line);
}

void drawNoTime(const Readings &r) {
  if (uiPortrait()) {  // dashes for the hours and minutes, the reason under them
    oled.setFont(u8g2_font_logisoso32_tn);
    uiCenter(38, "--");
    uiCenter(78, "--");
    char line[32];
    if (!r.gpsOn) {
      snprintf(line, sizeof line, "GPS is off:  no time");
    } else {
      snprintf(line, sizeof line, "Waiting for GPS  (%lu sats)", r.gpsSats);
    }
    const char *text[] = {line};
    uiLines(text, 1, 92, uiH() - 22);
    drawFooter(r, 0);
    return;
  }
  oled.setFont(u8g2_font_logisoso28_tn);
  uiCenter(34, "--:--");
  oled.setFont(FONT_SMALL);
  char line[32];
  if (!r.gpsOn) {
    uiCenter(46, "GPS is off: no time");
  } else {
    snprintf(line, sizeof line, "Waiting for GPS (%lu sats)", r.gpsSats);
    uiCenter(46, line);
  }
  drawFooter(r, 63);
}

// Portrait: hours over minutes, a seconds bar, the date.
void drawDigitalTall(const struct tm &t, const Readings &r) {
  char line[24];
  int w = uiW();
  int hour = t.tm_hour;
  if (!settings.clock24h) hour = hour % 12 ? hour % 12 : 12;
  oled.setFont(u8g2_font_logisoso32_tn);
  snprintf(line, sizeof line, settings.clock24h ? "%02d" : "%d", hour);
  uiCenter(36, line);
  snprintf(line, sizeof line, "%02d", t.tm_min);
  uiCenter(76, line);
  // Seconds: a bar filling across the screen under the minutes
  oled.drawFrame(4, 81, w - 8, 3);
  oled.drawHLine(5, 82, (w - 10) * t.tm_sec / 59);
  oled.setFont(FONT_BOLD);
  if (!settings.clock24h) {
    oled.setFont(FONT_TINY);
    uiRight(w, 6, t.tm_hour < 12 ? "AM" : "PM");
    oled.setFont(FONT_BOLD);
  }
  snprintf(line, sizeof line, "%s %d %s", DAYS[t.tm_wday], t.tm_mday, MONTHS[t.tm_mon]);
  uiCenter(97, line);
  drawFooter(r, 0);
}

void drawDigital(const struct tm &t, const Readings &r) {
  if (uiPortrait()) {
    drawDigitalTall(t, r);
    return;
  }
  char line[24];
  clockFormat(line, sizeof line, t, false);
  oled.setFont(u8g2_font_logisoso28_tn);
  int w = oled.getStrWidth(line);
  int x = (128 - w - 14) / 2;
  oled.drawStr(x, 34, line);
  snprintf(line, sizeof line, "%02d", t.tm_sec);
  oled.setFont(FONT_BOLD);
  oled.drawStr(x + w + 2, 34, line);
  if (!settings.clock24h) oled.drawStr(x + w + 2, 18, t.tm_hour < 12 ? "AM" : "PM");

  snprintf(line, sizeof line, "%s %d %s %d", DAYS[t.tm_wday], t.tm_mday, MONTHS[t.tm_mon], t.tm_year + 1900);
  uiCenter(48, line);
  oled.drawHLine(0, 53, 128);
  drawFooter(r, 63);
}

void hand(int cx, int cy, float turns, int len) {
  float a = turns * 2 * PI;
  oled.drawLine(cx, cy, cx + (int)lroundf(sinf(a) * len), cy - (int)lroundf(cosf(a) * len));
}

void drawAnalog(const struct tm &t, const Readings &r) {
  bool tall = uiPortrait();
  const int cx = 31, cy = tall ? 33 : 32, rad = 30;
  oled.drawCircle(cx, cy, rad);
  for (int i = 0; i < 12; i++) {
    float a = i * PI / 6;
    int in = i % 3 == 0 ? rad - 6 : rad - 3;
    oled.drawLine(cx + sinf(a) * in, cy - cosf(a) * in, cx + sinf(a) * (rad - 1), cy - cosf(a) * (rad - 1));
  }
  float sec = t.tm_sec / 60.0f;
  float min = (t.tm_min + sec) / 60.0f;
  float hr = (t.tm_hour % 12 + min) / 12.0f;
  hand(cx, cy, hr, 15);
  hand(cx + 1, cy, hr, 15);  // thicker hour hand
  hand(cx, cy, min, 24);
  hand(cx, cy, sec, 27);
  oled.drawDisc(cx, cy, 2);

  char line[24];
  if (tall) {  // the time, date and footer under the face
    oled.setFont(FONT_BOLD);
    clockFormat(line, sizeof line, t, false);
    uiCenter(80, line);
    snprintf(line, sizeof line, "%s %d %s", DAYS[t.tm_wday], t.tm_mday, MONTHS[t.tm_mon]);
    uiCenter(94, line);
    drawFooter(r, 0);
    return;
  }
  oled.setFont(FONT_BOLD);
  clockFormat(line, sizeof line, t, false);
  uiRight(127, 14, line);
  snprintf(line, sizeof line, "%s %d", DAYS[t.tm_wday], t.tm_mday);
  uiRight(127, 28, line);
  oled.setFont(FONT_SMALL);
  uiRight(127, 38, MONTHS[t.tm_mon]);

  if (r.bmeOk) {
    snprintf(line, sizeof line, "%.1f", r.tempC);
    int w = oled.getStrWidth(line);
    oled.drawStr(127 - w - 9, 50, line);
    uiDegree(127 - 8, 43);
    oled.drawStr(127 - 4, 50, "C");
  }
  const BatteryInfo &b = battery();
  uiBattery(128 - 13, 56, b.percent, b.state == ChargeState::Charging);
  uiBatteryLabel(line, sizeof line);
  uiRight(128 - 16, 63, line);
}

}  // namespace

void appClock() {
  while (true) {
    switch (inputPoll()) {
      case Event::Back:
        return;
      case Event::Select:
        settings.clockFace ^= 1;
        settingsSave();
        uiClick();
        break;
      default:
        break;
    }
    const Readings &r = sensorsRead();
    struct tm t;
    oled.clearBuffer();
    if (!clockLocal(t)) {
      drawNoTime(r);
    } else if (settings.clockFace == 0) {
      drawDigital(t, r);
    } else {
      drawAnalog(t, r);
    }
    uiSend();
    delay(100);
  }
}
