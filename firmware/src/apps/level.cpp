// Tools on the LIS3DSH: bubble level (lying flat), inclinometer (standing on
// an edge) and a g-meter with peak hold.
//
// Lever: CW / CCW = page, push = zero here (level, angle) / reset peak, hold = back.
#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"

namespace {

enum Page { BUBBLE, ANGLE, GMETER, PAGES };

constexpr float SMOOTH = 0.25f;          // low-pass on the readings
constexpr float LEVEL_DEG = 0.5f;        // "level" within this
constexpr uint32_t SCREEN_MS = 120000;   // a level is often left on a shelf
constexpr float RAD2DEG = 180.0f / PI;

float gx = 0, gy = 0, gz = 1;      // smoothed, screen axes, g
float zeroX = 0, zeroY = 0;        // bubble offsets from the last "zero here"
float zeroAngle = 0;
float peak = 0;
float trace[100];
int traceHead = 0;
bool wasLevel = false;

void drawBubble() {
  const int cx = 32, cy = 38, rad = 24;
  float ax = atan2f(gx, fabsf(gz)) * RAD2DEG - zeroX;
  float ay = atan2f(gy, fabsf(gz)) * RAD2DEG - zeroY;

  oled.drawCircle(cx, cy, rad);
  oled.drawCircle(cx, cy, 6);
  oled.drawHLine(cx - rad, cy, 6);
  oled.drawHLine(cx + rad - 5, cy, 6);
  oled.drawVLine(cx, cy - rad, 6);
  oled.drawVLine(cx, cy + rad - 5, 6);
  // The bubble floats to the high side, against the pull of gravity; full
  // deflection at 10 degrees.
  float bx = -ax / 10 * (rad - 5), by = -ay / 10 * (rad - 5);
  float d = sqrtf(bx * bx + by * by);
  if (d > rad - 5) {
    bx *= (rad - 5) / d;
    by *= (rad - 5) / d;
  }
  oled.drawDisc(cx + (int)lroundf(bx), cy + (int)lroundf(by), 4);

  char line[16];
  oled.setFont(FONT_BOLD);
  snprintf(line, sizeof line, "X %+.1f", ax);
  oled.drawStr(66, 26, line);
  snprintf(line, sizeof line, "Y %+.1f", ay);
  oled.drawStr(66, 39, line);
  bool level = fabsf(ax) < LEVEL_DEG && fabsf(ay) < LEVEL_DEG;
  if (level) {
    oled.drawRBox(66, 45, 44, 13, 3);
    oled.setDrawColor(0);
    oled.drawStr(71, 55, "LEVEL");
    oled.setDrawColor(1);
  }
  if (level && !wasLevel && settings.haptics) vibrate(40);
  wasLevel = level;
}

void drawAngle() {
  char line[16];
  if (fabsf(gz) > 0.8f) {
    oled.setFont(FONT_BOLD);
    uiCenter(32, "Stand it on an edge");
    oled.setFont(FONT_SMALL);
    uiCenter(46, "flat: use the bubble");
    return;
  }
  // 0 with the bottom edge down; positive turning clockwise
  float angle = atan2f(gx, gy) * RAD2DEG - zeroAngle;
  if (angle > 180) angle -= 360;
  if (angle < -180) angle += 360;

  // The real horizon as the tilted board sees it, against the board's own level
  // ticks: line them up for 0.
  const int cx = 100, cy = 36, len = 22;
  float a = -angle * PI / 180;
  int dx = (int)lroundf(cosf(a) * len), dy = (int)lroundf(sinf(a) * len);
  oled.drawLine(cx - dx, cy - dy, cx + dx, cy + dy);
  oled.drawCircle(cx, cy, 3);
  oled.drawHLine(cx - len - 4, cy, 4);
  oled.drawHLine(cx + len + 1, cy, 4);

  oled.setFont(u8g2_font_logisoso22_tn);
  snprintf(line, sizeof line, "%.1f", fabsf(angle));
  oled.drawStr(0, 42, line);
  uiDegree(oled.getStrWidth(line) + 2, 20);
  oled.setFont(FONT_SMALL);
  oled.drawStr(0, 56, angle > 0.05f ? "clockwise" : angle < -0.05f ? "anticlockwise" : "plumb");
}

void drawGMeter(float g) {
  char line[24];
  oled.setFont(u8g2_font_logisoso18_tn);
  snprintf(line, sizeof line, "%.2f", g);
  oled.drawStr(0, 32, line);
  int w = oled.getStrWidth(line);
  oled.setFont(FONT_BOLD);
  oled.drawStr(w + 3, 32, "g");
  oled.setFont(FONT_SMALL);
  snprintf(line, sizeof line, "peak %.2f g", peak);
  uiRight(127, 22, line);

  // Trace of |a| over the last ~3 s, 0..3 g
  const int top = 36, h = 24;
  oled.drawFrame(0, top, 128, h + 2);
  int prevY = 0;
  for (int i = 0; i < 100; i++) {
    float v = trace[(traceHead + i) % 100];
    int y = top + h - (int)(constrain(v, 0.0f, 3.0f) / 3.0f * (h - 1));
    int x = 14 + i;
    if (i) oled.drawLine(x - 1, prevY, x, y);
    prevY = y;
  }
  int oneG = top + h - (int)((h - 1) / 3.0f);
  for (int x = 2; x < 126; x += 3) oled.drawPixel(x, oneG);
  oled.setFont(FONT_TINY);
  oled.drawStr(2, oneG - 1, "1g");
}

}  // namespace

void appLevel() {
  int page = BUBBLE;
  powerScreenTimeout(SCREEN_MS);
  for (float &v : trace) v = 1;

  while (true) {
    float ax, ay, az;
    bool accelOk = accelReadG(ax, ay, az);
    if (accelOk) {
      powerMotion(ax, ay, az);
      gx += (GRAVITY_SCREEN_X(ax, ay, az) - gx) * SMOOTH;
      gy += (GRAVITY_SCREEN_Y(ax, ay, az) - gy) * SMOOTH;
      gz += (az - gz) * SMOOTH;
      float g = sqrtf(ax * ax + ay * ay + az * az);
      trace[traceHead] = g;
      traceHead = (traceHead + 1) % 100;
      peak = max(peak, g);
    }

    switch (inputPoll()) {
      case Event::Back:
        powerScreenTimeout(0);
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
        if (page == BUBBLE) {
          zeroX = atan2f(gx, fabsf(gz)) * RAD2DEG;
          zeroY = atan2f(gy, fabsf(gz)) * RAD2DEG;
          uiToast("Zeroed");
        } else if (page == ANGLE) {
          zeroAngle = atan2f(gx, gy) * RAD2DEG;
          uiToast("Zeroed");
        } else {
          peak = 0;
        }
        uiSelect();
        break;
      default:
        break;
    }

    static const char *const TITLES[] = {"Level", "Angle", "G-meter"};
    oled.clearBuffer();
    uiHeader(TITLES[page]);
    if (!accelOk) {
      uiCenter(36, "LIS3DSH not found");
    } else if (page == BUBBLE) {
      drawBubble();
    } else if (page == ANGLE) {
      drawAngle();
    } else {
      drawGMeter(trace[(traceHead + 99) % 100]);
    }
    uiDots(63, PAGES, page);
    uiSend();
    delay(30);
  }
}
