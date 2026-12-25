// GPS: position, speed, a trip odometer that keeps counting in the background,
// a saved "home" with distance and an arrow back to it, and signal details.
//
// Lever: CW / CCW = page, push = reset trip / save home, hold = back.
#include <Arduino.h>
#include <math.h>
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include "apps.h"
#include "display.h"
#include "input.h"
#include "sensors.h"
#include "settings.h"

namespace {

enum Page { POSITION, SPEED, TRIP, HOME, SIGNAL, PAGES };

constexpr float MOVING_KMH = 2.0f;   // below this, position jitter isn't travel
constexpr float MAX_STEP_M = 100.0f; // per second; anything more is a glitch

struct Trip {
  double meters;
  float maxKmh;
  uint32_t movingMs;
  double lastLat, lastLng;
  bool haveLast;
  uint32_t lastAt;
} trip = {};

bool homeLoaded = false, homeSet = false;
double homeLat = 0, homeLng = 0;

void loadHome() {
  if (homeLoaded) return;
  Preferences prefs;
  prefs.begin("nav", true);
  homeSet = prefs.isKey("lat");
  homeLat = prefs.getDouble("lat", 0);
  homeLng = prefs.getDouble("lng", 0);
  prefs.end();
  homeLoaded = true;
}

void saveHome(double lat, double lng) {
  Preferences prefs;
  prefs.begin("nav", false);
  prefs.putDouble("lat", lat);
  prefs.putDouble("lng", lng);
  prefs.end();
  homeLat = lat;
  homeLng = lng;
  homeSet = true;
}

void formatDistance(char *buf, size_t len, double m) {
  if (m < 1000) {
    snprintf(buf, len, "%.0f m", m);
  } else if (m < 100000) {
    snprintf(buf, len, "%.2f km", m / 1000);
  } else {
    snprintf(buf, len, "%.0f km", m / 1000);
  }
}

void formatDuration(char *buf, size_t len, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(buf, len, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
}

// Filled arrow pointing at `deg` (0 = up), inside a circle.
void drawArrow(int cx, int cy, int r, float deg) {
  float a = deg * PI / 180;
  auto px = [&](float ang, float len) { return cx + (int)lroundf(sinf(ang) * len); };
  auto py = [&](float ang, float len) { return cy - (int)lroundf(cosf(ang) * len); };
  oled.drawTriangle(px(a, r - 3), py(a, r - 3), px(a + 2.5f, r - 6), py(a + 2.5f, r - 6), px(a, 0), py(a, 0));
  oled.drawTriangle(px(a, r - 3), py(a, r - 3), px(a - 2.5f, r - 6), py(a - 2.5f, r - 6), px(a, 0), py(a, 0));
  oled.drawCircle(cx, cy, r);
}

// Each page in portrait: the picture (radar, arrows) on top, the figures under it.
void drawSearchingTall(const Readings &r) {
  const int cx = uiW() / 2, cy = 58, rad = 18;
  float a = (millis() % 2000) / 2000.0f * 2 * PI;
  oled.drawCircle(cx, cy, rad);
  oled.drawCircle(cx, cy, rad / 2);
  oled.drawLine(cx, cy, cx + sinf(a) * rad, cy - cosf(a) * rad);
  oled.drawPixel(cx, cy);
  oled.setFont(FONT_BOLD);
  uiCenter(34, "Searching");
  char l[3][24];
  snprintf(l[0], 24, "%lu satellites", r.gpsSats);
  snprintf(l[1], 24, "%s", r.gpsChars ? "Needs open sky" : "No data from GPS");
  l[2][0] = 0;
  if (r.gpsTimeOk && (r.hour || r.minute || r.second)) {
    snprintf(l[2], 24, "%02d:%02d:%02d UTC", r.hour, r.minute, r.second);
  }
  const char *text[3] = {l[0], l[1], l[2]};
  uiLines(text, l[2][0] ? 3 : 2, 88, uiH() - 7);
}

void drawPositionTall(const Readings &r) {
  char line[32];
  int w = uiW();
  for (int i = 0; i < 2; i++) {
    double v = i ? r.lng : r.lat;
    snprintf(line, sizeof line, "%c %.5f", i ? (v >= 0 ? 'E' : 'W') : (v >= 0 ? 'N' : 'S'), fabs(v));
    oled.setFont(FONT_BOLD);
    if ((int)oled.getStrWidth(line) > w) oled.setFont(FONT_SMALL);
    oled.drawStr(0, 36 + i * 14, line);
  }
  char l[3][24];
  snprintf(l[0], 24, "Alt %.0f m", r.altM);
  snprintf(l[1], 24, "%lu sats", r.gpsSats);
  snprintf(l[2], 24, "HDOP %.1f", r.hdop);
  const char *text[3] = {l[0], l[1], l[2]};
  uiLines(text, 3, 70, uiH() - 7);
}

void drawSpeedTall(const Readings &r) {
  char line[24];
  int w = uiW();
  snprintf(line, sizeof line, "%.1f", r.speedKmh);
  uiBigFont(line, w - 2);
  uiCenter(56, line);
  oled.setFont(FONT_SMALL);
  uiCenter(66, "km/h");
  snprintf(line, sizeof line, "max %.1f", trip.maxKmh);
  uiCenter(77, line);
  if (r.courseOk && r.speedKmh >= MOVING_KMH) {
    drawArrow(w / 2, 96, 13, r.courseDeg);
    snprintf(line, sizeof line, "%s %.0f", TinyGPSPlus::cardinal(r.courseDeg), r.courseDeg);
    uiCenter(120, line);
  }
}

void drawTripTall() {
  char line[24];
  snprintf(line, sizeof line, "%.2f", trip.meters / 1000);
  uiBigFont(line, uiW() - 2);
  uiCenter(56, line);
  oled.setFont(FONT_BOLD);
  uiCenter(68, "km");
  char l[3][32], dur[16];
  formatDuration(dur, sizeof dur, trip.movingMs);
  float avg = trip.movingMs ? trip.meters / 1000 / (trip.movingMs / 3600000.0) : 0;
  snprintf(l[0], 32, "moving  %s", dur);
  snprintf(l[1], 32, "avg %.1f", avg);
  snprintf(l[2], 32, "max %.1f km/h", trip.maxKmh);
  const char *text[3] = {l[0], l[1], l[2]};
  uiLines(text, 3, 82, uiH() - 7);
}

void drawSearching(const Readings &r) {
  if (uiPortrait()) {
    drawSearchingTall(r);
    return;
  }
  // Radar sweep while there is no fix
  const int cx = 100, cy = 38, rad = 18;
  float a = (millis() % 2000) / 2000.0f * 2 * PI;
  oled.drawCircle(cx, cy, rad);
  oled.drawCircle(cx, cy, rad / 2);
  oled.drawLine(cx, cy, cx + sinf(a) * rad, cy - cosf(a) * rad);
  oled.drawPixel(cx, cy);

  char line[24];
  oled.setFont(FONT_BOLD);
  oled.drawStr(0, 26, "Searching");
  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "%lu satellites", r.gpsSats);
  oled.drawStr(0, 38, line);
  oled.drawStr(0, 48, r.gpsChars ? "Needs open sky" : "No data from GPS");
  if (r.gpsTimeOk && (r.hour || r.minute || r.second)) {
    snprintf(line, sizeof line, "%02d:%02d:%02d UTC", r.hour, r.minute, r.second);
    oled.drawStr(0, 58, line);
  }
}

void drawPosition(const Readings &r) {
  if (uiPortrait()) {
    drawPositionTall(r);
    return;
  }
  char line[32];
  oled.setFont(FONT_BOLD);
  snprintf(line, sizeof line, "%c %.5f", r.lat >= 0 ? 'N' : 'S', fabs(r.lat));
  oled.drawStr(0, 25, line);
  snprintf(line, sizeof line, "%c %.5f", r.lng >= 0 ? 'E' : 'W', fabs(r.lng));
  oled.drawStr(0, 38, line);
  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "Alt %.0f m", r.altM);
  oled.drawStr(0, 50, line);
  snprintf(line, sizeof line, "%lu sats  HDOP %.1f", r.gpsSats, r.hdop);
  oled.drawStr(0, 59, line);
}

void drawSpeed(const Readings &r) {
  if (uiPortrait()) {
    drawSpeedTall(r);
    return;
  }
  char line[24];
  oled.setFont(u8g2_font_logisoso28_tn);
  snprintf(line, sizeof line, "%.1f", r.speedKmh);
  int w = oled.getStrWidth(line);
  oled.drawStr(0, 44, line);
  oled.setFont(FONT_SMALL);
  oled.drawStr(w + 3, 44, "km/h");
  if (r.courseOk && r.speedKmh >= MOVING_KMH) {
    drawArrow(110, 30, 14, r.courseDeg);
    snprintf(line, sizeof line, "%s %.0f", TinyGPSPlus::cardinal(r.courseDeg), r.courseDeg);
    oled.drawStr(96, 56, line);
  }
  snprintf(line, sizeof line, "max %.1f", trip.maxKmh);
  oled.drawStr(0, 56, line);
}

void drawTrip() {
  if (uiPortrait()) {
    drawTripTall();
    return;
  }
  char line[24];
  oled.setFont(u8g2_font_logisoso22_tn);
  snprintf(line, sizeof line, "%.2f", trip.meters / 1000);
  int w = oled.getStrWidth(line);
  oled.drawStr(0, 37, line);
  oled.setFont(FONT_BOLD);
  oled.drawStr(w + 3, 37, "km");
  oled.setFont(FONT_SMALL);
  formatDuration(line, sizeof line, trip.movingMs);
  oled.drawStr(0, 48, "moving");
  uiRight(127, 48, line);
  float avg = trip.movingMs ? trip.meters / 1000 / (trip.movingMs / 3600000.0) : 0;
  snprintf(line, sizeof line, "avg %.1f  max %.1f km/h", avg, trip.maxKmh);
  oled.drawStr(0, 57, line);
}

void drawHome(const Readings &r) {
  char line[32];
  loadHome();
  bool tall = uiPortrait();
  int w = uiW();
  if (tall && (!homeSet || !r.gpsFix)) {
    oled.setFont(FONT_BOLD);
    uiCenter(40, homeSet ? "Home saved" : "No home");
    const char *text[] = {homeSet ? "Waiting for a fix"
                                  : "Push to save where you are as home, then it points the way back."};
    uiLines(text, 1, 56, uiH() - 7);
    return;
  }
  if (!homeSet) {
    oled.setFont(FONT_BOLD);
    oled.drawStr(0, 28, "No home saved");
    oled.setFont(FONT_SMALL);
    oled.drawStr(0, 42, "Push to save where");
    oled.drawStr(0, 51, "you are as home, then");
    oled.drawStr(0, 60, "it points the way back.");
    return;
  }
  if (!r.gpsFix) {
    oled.setFont(FONT_BOLD);
    oled.drawStr(0, 30, "Home saved");
    oled.setFont(FONT_SMALL);
    oled.drawStr(0, 44, "Waiting for a fix");
    return;
  }
  double dist = TinyGPSPlus::distanceBetween(r.lat, r.lng, homeLat, homeLng);
  float bearing = TinyGPSPlus::courseTo(r.lat, r.lng, homeLat, homeLng);
  bool moving = r.courseOk && r.speedKmh >= MOVING_KMH;
  // Moving: the arrow is relative to the direction of travel ("ahead" is up).
  // Standing still there is no heading, so it's a north-up compass bearing.
  float shown = moving ? fmodf(bearing - r.courseDeg + 360, 360) : bearing;
  if (tall) {  // the arrow on top, the distance and bearing under it
    drawArrow(w / 2, 57, 21, shown);
    if (!moving) {
      oled.setFont(FONT_TINY);
      oled.drawStr(w / 2 - 1, 34, "N");
    }
    oled.setFont(FONT_BOLD);
    formatDistance(line, sizeof line, dist);
    uiCenter(94, line);
    oled.setFont(FONT_SMALL);
    snprintf(line, sizeof line, "%s %.0f", TinyGPSPlus::cardinal(bearing), bearing);
    uiCenter(105, line);
    oled.setFont(FONT_TINY);
    uiCenter(117, moving ? "arrow: ahead=up" : "arrow: north=up");
    return;
  }
  drawArrow(22, 37, 21, shown);
  if (!moving) {
    oled.setFont(FONT_TINY);
    oled.drawStr(20, 21, "N");
  }

  oled.setFont(FONT_BOLD);
  formatDistance(line, sizeof line, dist);
  uiRight(127, 28, line);
  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "%s %.0f", TinyGPSPlus::cardinal(bearing), bearing);
  uiRight(127, 40, line);
  uiRight(127, 52, moving ? "arrow: ahead=up" : "arrow: north=up");
}

void drawSignal(const Readings &r) {
  char l[5][32];
  snprintf(l[0], 32, "Power %s  %lu sats", r.gpsOn ? "on" : "off", r.gpsSats);
  snprintf(l[1], 32, "Fix %s  HDOP %.1f", r.gpsFix ? "yes" : "no", r.hdop);
  l[2][0] = 0;  // a blank line keeps the landscape rows where they were
  if (r.fixAgeMs != UINT32_MAX) snprintf(l[2], 32, "Fix age %.1f s", r.fixAgeMs / 1000.0f);
  snprintf(l[3], 32, "NMEA %lu ok  %lu bad", r.gpsSentences, r.gpsBad);
  snprintf(l[4], 32, "PPS %lu  chars %lu", r.gpsPps, r.gpsChars);
  const char *text[5] = {l[0], l[1], l[2], l[3], l[4]};
  uiLines(text, 5, uiTop() + 8, uiH() - 7);
}

}  // namespace

void gpsService() {
  static uint32_t at = 0;
  if (millis() - at < 1000) return;
  at = millis();
  if (!gpsHasFix()) {
    trip.haveLast = false;
    return;
  }
  const Readings &r = sensorsRead();
  if (!r.speedOk || r.speedKmh < MOVING_KMH || r.hdop > 5) {
    trip.haveLast = false;
    return;
  }
  if (trip.haveLast) {
    double step = TinyGPSPlus::distanceBetween(trip.lastLat, trip.lastLng, r.lat, r.lng);
    uint32_t dt = millis() - trip.lastAt;
    if (step < MAX_STEP_M * max(1u, dt / 1000)) {
      trip.meters += step;
      trip.movingMs += dt;
    }
  }
  trip.maxKmh = max(trip.maxKmh, r.speedKmh);
  trip.lastLat = r.lat;
  trip.lastLng = r.lng;
  trip.lastAt = millis();
  trip.haveLast = true;
}

void appGps() {
  static int page = POSITION;
  // With Settings > GPS = Off it still runs while this screen is open.
  bool switchedOn = !gpsPowered();
  if (switchedOn) {
    gpsPower(true);
    uiToast("GPS on while open");
  }

  while (true) {
    const Readings &r = sensorsRead();
    switch (inputPoll()) {
      case Event::Back:
        if (switchedOn) gpsPower(false);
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
        if (page == TRIP && uiConfirm("Trip", "Reset the trip?")) {
          trip = {};
        } else if (page == HOME) {
          if (!r.gpsFix) {
            uiToast("Needs a GPS fix");
          } else if (uiConfirm("Home", "Save here as home?")) {
            saveHome(r.lat, r.lng);
            uiToast("Home saved");
          }
        }
        break;
      default:
        break;
    }

    static const char *const TITLES[] = {"GPS", "Speed", "Trip", "Home", "Signal"};
    oled.clearBuffer();
    uiHeader(TITLES[page]);
    if (page == TRIP) {
      drawTrip();
    } else if (page == SIGNAL) {
      drawSignal(r);
    } else if (page == HOME) {
      drawHome(r);
    } else if (!r.gpsFix) {
      drawSearching(r);
    } else if (page == POSITION) {
      drawPosition(r);
    } else {
      drawSpeed(r);
    }
    uiDots(uiH() - 1, PAGES, page);
    uiSend();
    delay(100);
  }
}
