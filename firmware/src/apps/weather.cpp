// Weather station on the BME280: current conditions with a pressure-trend
// forecast, 24 h graphs (logged in the background, also while asleep) and a
// barometric altimeter.
//
// Lever: CW / CCW = page, push = graph span (graphs) or calibrate (altimeter),
// hold = back.
#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "display.h"
#include "history.h"
#include "input.h"
#include "sensors.h"

namespace {

enum Page { NOW, TEMP, HUMIDITY, PRESSURE, ALTITUDE, PAGES };

const uint32_t SPANS_MS[] = {2 * 3600000UL, 6 * 3600000UL, 24 * 3600000UL};
const char *const SPAN_NAMES[] = {"2h", "6h", "24h"};
int span = 2;
float qnh = 1013.25f;  // sea-level pressure for the altimeter, hPa

float tempOf(const Sample &s) { return s.tempC10 / 10.0f; }
float humidityOf(const Sample &s) { return s.humidity10 / 10.0f; }
float pressureOf(const Sample &s) { return s.pressure10 / 10.0f; }

float dewPoint(float t, float rh) {
  float g = logf(max(rh, 1.0f) / 100.0f) + 17.62f * t / (243.12f + t);
  return 243.12f * g / (17.62f - g);
}

float altitudeFor(float hpa) { return 44330.0f * (1.0f - powf(hpa / qnh, 1.0f / 5.255f)); }

// A Zambretti-style reading of the 3 h pressure change.
const char *forecast(float trend) {
  if (isnan(trend)) return "Trend in 3 h";
  if (trend <= -3.0f) return "Storm likely";
  if (trend <= -1.6f) return "Falling: rain?";
  if (trend <= -0.5f) return "Falling slowly";
  if (trend < 0.5f) return "Steady";
  if (trend < 1.6f) return "Rising slowly";
  return "Rising: clearing";
}

void drawTrendArrow(int x, int y, float trend) {
  // 9 x 9 box; arrow up, down or flat
  if (isnan(trend) || fabsf(trend) < 0.5f) {
    oled.drawHLine(x, y + 4, 8);
    oled.drawLine(x + 5, y + 1, x + 8, y + 4);
    oled.drawLine(x + 5, y + 7, x + 8, y + 4);
  } else if (trend > 0) {
    oled.drawLine(x + 1, y + 8, x + 8, y + 1);
    oled.drawHLine(x + 4, y + 1, 5);
    oled.drawVLine(x + 8, y + 1, 5);
  } else {
    oled.drawLine(x + 1, y + 1, x + 8, y + 8);
    oled.drawHLine(x + 4, y + 8, 5);
    oled.drawVLine(x + 8, y + 4, 5);
  }
}

const char *feeling(const Readings &r) {
  return r.tempC >= 32 ? "Hot" : r.tempC <= 8 ? "Cold" : r.humidity < 30 ? "Dry" : r.humidity > 70 ? "Humid" : "Comfy";
}

// Portrait: temperature, then humidity and pressure, the forecast, the feel.
void drawNowTall(const Readings &r) {
  char line[32];
  int w = uiW();
  uiHeader("Weather");
  oled.setFont(u8g2_font_logisoso22_tn);
  snprintf(line, sizeof line, "%.1f", r.tempC);
  int tw = oled.getStrWidth(line), x = max(0, (w - tw - 10) / 2);
  oled.drawStr(x, 50, line);
  uiDegree(x + tw + 1, 28);
  oled.setFont(FONT_SMALL);
  oled.drawStr(x + tw + 5, 35, "C");
  oled.setFont(FONT_BOLD);

  snprintf(line, sizeof line, "%.0f%%", r.humidity);
  uiRight(w - 1, 64, line);
  snprintf(line, sizeof line, "%.1f", r.pressureHpa);
  uiRight(w - 1, 76, line);
  oled.setFont(FONT_TINY);
  oled.drawStr(0, 64, "RH");
  oled.drawStr(0, 76, "hPa");

  float trend = pressureTrend3h();
  drawTrendArrow(0, 82, trend);
  oled.setFont(FONT_BOLD);
  char lines[2][UI_LINE_MAX + 1];
  int n = uiWrap(forecast(trend), w - 12, lines, 2);
  for (int i = 0; i < n; i++) oled.drawStr(12, 90 + i * 10, lines[i]);

  oled.setFont(FONT_SMALL);
  oled.drawStr(0, 114, feeling(r));
  snprintf(line, sizeof line, "dew point %.0f", dewPoint(r.tempC, r.humidity));
  if ((int)oled.getStrWidth(line) > w - 4) snprintf(line, sizeof line, "dew %.0f", dewPoint(r.tempC, r.humidity));
  oled.drawStr(0, 124, line);
  uiDegree(oled.getStrWidth(line) + 1, 117);
}

void drawNow(const Readings &r) {
  if (uiPortrait()) {
    drawNowTall(r);
    return;
  }
  char line[32];
  uiHeader("Weather");
  oled.setFont(u8g2_font_logisoso22_tn);
  snprintf(line, sizeof line, "%.1f", r.tempC);
  oled.drawStr(0, 37, line);
  int x = oled.getStrWidth(line) + 2;
  uiDegree(x, 15);
  oled.setFont(FONT_BOLD);
  oled.drawStr(x + 4, 24, "C");

  oled.setFont(FONT_BOLD);
  snprintf(line, sizeof line, "%.0f%%", r.humidity);
  uiRight(127, 23, line);
  int rhX = 127 - oled.getStrWidth(line) - 2;
  snprintf(line, sizeof line, "%.1f", r.pressureHpa);
  uiRight(127, 36, line);
  oled.setFont(FONT_TINY);
  uiRight(rhX, 23, "RH");
  uiRight(127, 43, "hPa");

  float trend = pressureTrend3h();
  drawTrendArrow(0, 44, trend);
  oled.setFont(FONT_BOLD);
  oled.drawStr(12, 52, forecast(trend));

  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "%s, dew point %.0f", feeling(r), dewPoint(r.tempC, r.humidity));
  oled.drawStr(0, 62, line);
  uiDegree(oled.getStrWidth(line) + 1, 55);
}

void drawGraph(const char *title, float (*field)(const Sample &), const char *fmt, const char *now) {
  char line[24];
  snprintf(line, sizeof line, "%s %s", title, SPAN_NAMES[span]);
  uiHeader(line);
  float values[64];
  historySeries(values, 64, SPANS_MS[span], field);
  const char *nowText = historyCount() < 2 ? "collecting..." : now;
  snprintf(line, sizeof line, "-%s", SPAN_NAMES[span]);
  if (uiPortrait()) {  // a tall graph, its time axis, the value now under it
    int w = uiW(), h = uiH(), top = uiTop();
    uiGraph(0, top, w, h - top - 22, values, 64, fmt);
    oled.setFont(FONT_TINY);
    oled.drawStr(0, h - 16, line);
    uiRight(w, h - 16, "now");
    oled.setFont(FONT_BOLD);
    uiCenter(h - 2, nowText);
    return;
  }
  uiGraph(0, 13, 128, 42, values, 64, fmt);
  oled.setFont(FONT_TINY);
  oled.drawStr(0, 63, line);
  uiRight(128, 63, "now");
  uiCenter(63, nowText);
}

void drawAltitude(const Readings &r) {
  char line[32];
  uiHeader("Altimeter");
  if (uiPortrait()) {  // metres, then the sea-level pressure, then the hint
    snprintf(line, sizeof line, "%.0f", altitudeFor(r.pressureHpa));
    uiBigFont(line, uiW() - 2);
    uiCenter(62, line);
    oled.setFont(FONT_BOLD);
    uiCenter(76, "m");
    oled.setFont(FONT_SMALL);
    uiCenter(92, "Sea level");
    snprintf(line, sizeof line, "%.1f hPa", qnh);
    uiCenter(101, line);
    if (r.gpsFix) snprintf(line, sizeof line, "push: match  GPS %.0f m", r.altM);
    else snprintf(line, sizeof line, "GPS fix lets  push calibrate");
    uiHints(line);
    return;
  }
  oled.setFont(u8g2_font_logisoso22_tn);
  snprintf(line, sizeof line, "%.0f", altitudeFor(r.pressureHpa));
  int w = oled.getStrWidth(line);
  oled.drawStr((128 - w - 12) / 2, 38, line);
  oled.setFont(FONT_BOLD);
  oled.drawStr((128 - w - 12) / 2 + w + 3, 38, "m");
  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "Sea level %.1f hPa", qnh);
  uiCenter(50, line);
  if (r.gpsFix) {
    snprintf(line, sizeof line, "push: match GPS %.0f m", r.altM);
  } else {
    snprintf(line, sizeof line, "GPS fix lets push calibrate");
  }
  oled.setFont(FONT_TINY);
  uiCenter(62, line);
}

}  // namespace

void appWeather() {
  int page = NOW;
  while (true) {
    const Readings &r = sensorsRead();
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
      case Event::Select:
        if (page == ALTITUDE) {
          if (r.gpsFix && r.bmeOk) {
            qnh = r.pressureHpa / powf(1.0f - r.altM / 44330.0f, 5.255f);
            uiToast("Calibrated");
            uiSelect();
          } else {
            uiToast("Needs a GPS fix");
          }
        } else if (page != NOW) {
          span = (span + 1) % 3;
          uiClick();
        }
        break;
      default:
        break;
    }

    oled.clearBuffer();
    if (!r.bmeOk) {
      uiHeader("Weather");
      if (uiPortrait()) {
        oled.setFont(FONT_SMALL);
        uiCenter(60, "BME280");
        uiCenter(70, "not found");
      } else {
        uiCenter(36, "BME280 not found");
      }
    } else {
      char now[24];
      switch (page) {
        case NOW:
          drawNow(r);
          break;
        case TEMP:
          snprintf(now, sizeof now, "%.1f C", r.tempC);
          drawGraph("Temp", tempOf, "%.1f", now);
          break;
        case HUMIDITY:
          snprintf(now, sizeof now, "%.0f %%", r.humidity);
          drawGraph("Humidity", humidityOf, "%.0f%%", now);
          break;
        case PRESSURE:
          snprintf(now, sizeof now, "%.1f hPa", r.pressureHpa);
          drawGraph("Pressure", pressureOf, "%.1f", now);
          break;
        case ALTITUDE:
          drawAltitude(r);
          break;
      }
    }
    uiSend();
    delay(100);
  }
}
