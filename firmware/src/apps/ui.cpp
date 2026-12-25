#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "mesh.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "sound.h"

static char toastText[48];
static uint32_t toastUntil = 0;

void uiHeader(const char *title) {
  int w = uiW();
  bool tall = uiPortrait();
  int iconY = tall ? 0 : 2;

  const BatteryInfo &b = battery();
  int x = w - 13;
  uiBattery(x, iconY, b.percent, b.state == ChargeState::Charging);
  char pct[6];
  uiBatteryLabel(pct, sizeof pct);
  oled.setFont(FONT_TINY);
  x -= oled.getStrWidth(pct) + 2;
  oled.drawStr(x, iconY + 6, pct);

  const MiniIcon *icons[4];
  int n = 0;
  if (meshUnread()) icons[n++] = &MINI_MAIL;
  if (stopwatchRunning()) icons[n++] = &MINI_STOPWATCH;
  if (timerMsLeft()) icons[n++] = &MINI_ALARM;
  if (gpsHasFix()) icons[n++] = &MINI_SAT;

  if (tall) {
    // Icons from the left on the top line, the title under them
    for (int i = 0; i < n && i * 9 + 7 < x - 1; i++) uiMiniIcon(i * 9, iconY, *icons[i]);
    char shown[48];
    strlcpy(shown, title, sizeof shown);
    oled.setFont(FONT_BODY);
    if ((int)oled.getStrWidth(shown) > w) {
      oled.setFont(FONT_SMALL);
      uiClip(shown, w);
    }
    oled.drawStr(0, 19, shown);
    oled.drawHLine(0, 21, w);
  } else {
    // Icons leftwards from the battery, the title on the same line
    for (int i = n - 1; i >= 0; i--) uiMiniIcon(x -= 9, iconY, *icons[i]);
    oled.setFont(FONT_BODY);
    oled.drawStr(0, 9, title);
    oled.drawHLine(0, 11, w);
  }
  oled.setFont(FONT_BODY);
}

int uiTop() { return uiPortrait() ? 23 : 13; }

int uiWrap(const char *text, int width, char lines[][UI_LINE_MAX + 1], int maxLines) {
  int n = 0;
  const char *p = text;
  char buf[UI_LINE_MAX + 1];
  while (*p && n < maxLines) {
    while (*p == ' ') p++;
    if (!*p) break;
    size_t len = strlen(p), fit = 0;
    while (fit < len && fit < UI_LINE_MAX) {
      memcpy(buf, p, fit + 1);
      buf[fit + 1] = 0;
      if ((int)oled.getStrWidth(buf) > width) break;
      fit++;
    }
    if (!fit) fit = 1;
    size_t take = fit;
    if (fit < len && p[fit] != ' ') {  // back up to the last space, unless it's one long word
      size_t s = fit;
      while (s && p[s] != ' ') s--;
      if (s) take = s;
    }
    // Don't leave a unit alone on the last line ("250" / "K"): take the
    // number down with it.
    const char *rest = p + take;
    while (*rest == ' ') rest++;
    if (*rest && strlen(rest) <= 2 && !strchr(rest, ' ')) {
      size_t s = take;
      while (s && p[s - 1] == ' ') s--;
      while (s && p[s - 1] != ' ') s--;
      if (s > 1) take = s;
    }
    size_t end = take;
    while (end && p[end - 1] == ' ') end--;
    memcpy(lines[n], p, end);
    lines[n][end] = 0;
    n++;
    p += take;
  }
  return n;
}

void uiClip(char *text, int width) {
  if ((int)oled.getStrWidth(text) <= width) return;
  char buf[64];
  int n = min((int)strlen(text) - 2, (int)sizeof buf - 3);
  for (; n > 0; n--) {
    memcpy(buf, text, n);
    strcpy(buf + n, "..");
    if ((int)oled.getStrWidth(buf) <= width) break;
  }
  if (n <= 0) strcpy(buf, "..");
  strcpy(text, buf);
}

int uiLines(const char *const *text, int count, int y, int maxY) {
  constexpr int MAX = 24;
  static char lines[MAX][UI_LINE_MAX + 1];
  bool tall = uiPortrait();
  for (int pass = 0; pass < 2; pass++) {
    oled.setFont(pass ? FONT_TINY : FONT_SMALL);
    int step = pass ? 7 : 9, n = 0;
    for (int i = 0; i < count && n < MAX; i++) {
      if (!tall) {
        strlcpy(lines[n++], text[i], UI_LINE_MAX + 1);
        continue;
      }
      const char *p = text[i];
      while (*p && n < MAX) {
        const char *gap = strstr(p, "  ");
        char seg[UI_LINE_MAX * 2];
        size_t len = min(gap ? (size_t)(gap - p) : strlen(p), sizeof seg - 1);
        memcpy(seg, p, len);
        seg[len] = 0;
        n += uiWrap(seg, uiW() - 1, lines + n, MAX - n);
        p += len;
        while (*p == ' ') p++;
      }
    }
    if (!tall || pass == 1 || y + (n - 1) * step <= maxY) {
      for (int k = 0; k < n; k++) oled.drawStr(0, y + k * step, lines[k]);
      return y + n * step;
    }
  }
  return y;
}

void uiMessage(const char *title, const char *const *lines, int count) {
  while (true) {
    oled.clearBuffer();
    uiHeader(title);
    if (uiPortrait()) {
      uiLines(lines, count, uiTop() + 9, uiH() - 2);
    } else {
      for (int i = 0; i < count && i < 4; i++) oled.drawStr(0, 24 + i * 11, lines[i]);
    }
    uiSend();
    Event e = inputPoll();
    if (e == Event::Back || e == Event::Select) return;
    delay(20);
  }
}

bool uiConfirm(const char *title, const char *question) {
  while (true) {
    oled.clearBuffer();
    uiHeader(title);
    oled.setFont(FONT_BOLD);
    int yesX = 6, yesY = 46, noX = 66, noY = 46;
    if (uiPortrait()) {  // the question wrapped, the answers stacked
      char q[4][UI_LINE_MAX + 1];
      int n = uiWrap(question, uiW() - 2, q, 4);
      for (int i = 0; i < n; i++) uiCenter(uiTop() + 16 + i * 12, q[i]);
      yesX = noX = 4;
      yesY = uiH() - 36;
      noY = uiH() - 19;
    } else {
      uiCenter(32, question);
    }
    oled.setFont(FONT_SMALL);
    oled.drawRBox(yesX, yesY, 56, 13, 3);
    oled.setDrawColor(0);
    oled.drawStr(yesX + 5, yesY + 9, "push: yes");
    oled.setDrawColor(1);
    oled.drawRFrame(noX, noY, 56, 13, 3);
    oled.drawStr(noX + 8, noY + 9, "hold: no");
    uiSend();
    switch (inputPoll()) {
      case Event::Select:
        uiSelect();
        return true;
      case Event::Back:
        uiBack();
        return false;
      default:
        delay(20);
    }
  }
}

void uiSend() {
  if (toastUntil && (int32_t)(millis() - toastUntil) < 0 && uiPortrait()) {
    // Up to three lines of small text over the bottom of the screen
    oled.setFont(FONT_SMALL);
    char lines[4][UI_LINE_MAX + 1];
    int n = uiWrap(toastText, uiW() - 12, lines, 4);
    if (n > 3) {  // more than fits: say so
      n = 3;
      strlcat(lines[2], "..", sizeof lines[2]);
      uiClip(lines[2], uiW() - 12);
    }
    int w = 0;
    for (int i = 0; i < n; i++) w = max(w, (int)oled.getStrWidth(lines[i]));
    w += 10;
    int h = n * 9 + 6, x = (uiW() - w) / 2, y = uiH() - h - 2;
    oled.setDrawColor(0);
    oled.drawRBox(x - 2, y - 2, w + 4, h + 4, 5);
    oled.setDrawColor(1);
    oled.drawRBox(x, y, w, h, 4);
    oled.setDrawColor(0);
    for (int i = 0; i < n; i++) uiCenter(y + 10 + i * 9, lines[i]);
    oled.setDrawColor(1);
    oled.setFont(FONT_BODY);
  } else if (toastUntil && (int32_t)(millis() - toastUntil) < 0) {
    oled.setFont(FONT_BOLD);
    char shown[sizeof toastText];  // long ones (mesh messages) are cut to fit
    strlcpy(shown, toastText, sizeof shown);
    for (size_t n = strlen(shown); n > 4 && oled.getStrWidth(shown) > 110; n--) strcpy(shown + n - 3, "..");
    int w = oled.getStrWidth(shown) + 14;
    int x = (128 - w) / 2;
    oled.setDrawColor(0);
    oled.drawRBox(x - 2, 44, w + 4, 20, 5);
    oled.setDrawColor(1);
    oled.drawRBox(x, 46, w, 16, 4);
    oled.setDrawColor(0);
    oled.drawStr(x + 7, 58, shown);
    oled.setDrawColor(1);
    oled.setFont(FONT_BODY);
  } else {
    toastUntil = 0;
  }
  oled.sendBuffer();
}

void uiToast(const char *text, uint32_t ms) {
  strlcpy(toastText, text, sizeof toastText);
  toastUntil = millis() + ms;
  if (!toastUntil) toastUntil = 1;
}

void uiCenter(int y, const char *text) {
  oled.drawStr((uiW() - (int)oled.getStrWidth(text)) / 2, y, text);
}

void uiRight(int x, int y, const char *text) { oled.drawStr(x - oled.getStrWidth(text), y, text); }

void uiDegree(int x, int y) { oled.drawCircle(x + 1, y + 1, 1); }

void uiIcon(int x, int y, const Icon &icon, int size) {
  for (int dy = 0; dy < size; dy++) {
    const char *row = icon.rows[dy * 16 / size];
    for (int dx = 0; dx < size; dx++) {
      if (row[dx * 16 / size] == '#') oled.drawPixel(x + dx, y + dy);
    }
  }
}

void uiMiniIcon(int x, int y, const MiniIcon &icon) {
  for (int dy = 0; dy < 7; dy++) {
    for (int dx = 0; dx < 7; dx++) {
      if (icon.rows[dy][dx] == '#') oled.drawPixel(x + dx, y + dy);
    }
  }
}

void uiBatteryLabel(char *buf, size_t len) {
  if (settings.noBattery) snprintf(buf, len, "USB");
  else snprintf(buf, len, "%d%%", battery().percent);
}

void uiBattery(int x, int y, int percent, bool charging) {
  if (settings.noBattery) {  // a plug: cord, body, two pins
    oled.drawHLine(x, y + 3, 4);
    oled.drawBox(x + 4, y + 1, 5, 5);
    oled.drawHLine(x + 9, y + 2, 3);
    oled.drawHLine(x + 9, y + 4, 3);
    return;
  }
  oled.drawFrame(x, y, 11, 7);
  oled.drawBox(x + 11, y + 2, 2, 3);
  int fill = (9 * constrain(percent, 0, 100) + 50) / 100;
  if (percent < 10 && !charging && (millis() / 500) % 2) fill = 0;  // blink when nearly empty
  oled.drawBox(x + 1, y + 1, fill, 5);
  if (charging) {
    static const int8_t bolt[][2] = {{6, 1}, {5, 2}, {4, 3}, {5, 3}, {6, 3}, {5, 4}, {4, 5}};
    oled.setDrawColor(2);
    for (auto &p : bolt) oled.drawPixel(x + p[0], y + p[1]);
    oled.setDrawColor(1);
  }
}

void uiDots(int y, int count, int current) {
  int x = uiW() / 2 - (count - 1) * 3;
  for (int i = 0; i < count; i++, x += 6) {
    if (i == current) {
      oled.drawBox(x - 1, y - 1, 3, 3);
    } else {
      oled.drawPixel(x, y);
    }
  }
}

void uiBar(int x, int y, int w, int h, float frac) {
  oled.drawFrame(x, y, w, h);
  int fill = (int)((w - 4) * constrain(frac, 0.0f, 1.0f) + 0.5f);
  if (fill > 0) oled.drawBox(x + 2, y + 2, fill, h - 4);
}

void uiGraph(int x, int y, int w, int h, const float *values, int n, const char *fmt) {
  float lo = INFINITY, hi = -INFINITY;
  for (int i = 0; i < n; i++) {
    if (isnan(values[i])) continue;
    lo = min(lo, values[i]);
    hi = max(hi, values[i]);
  }
  oled.drawFrame(x, y, w, h);
  if (lo > hi) return;
  if (hi - lo < 1e-3f) {
    lo -= 0.5f;
    hi += 0.5f;
  }
  // Dotted grid at the quarters
  for (int q = 1; q < 4; q++) {
    for (int gx = x + 2; gx < x + w - 1; gx += 4) oled.drawPixel(gx, y + h * q / 4);
  }
  int prevX = -1, prevY = 0;
  for (int i = 0; i < n; i++) {
    if (isnan(values[i])) {
      prevX = -1;
      continue;
    }
    int px = x + 1 + (n > 1 ? i * (w - 3) / (n - 1) : (w - 2) / 2);
    int py = y + h - 2 - (int)((values[i] - lo) / (hi - lo) * (h - 4) + 0.5f);
    if (prevX >= 0) {
      oled.drawLine(prevX, prevY, px, py);
    } else {
      oled.drawPixel(px, py);
    }
    prevX = px;
    prevY = py;
  }
  char label[16];
  oled.setFont(FONT_TINY);
  snprintf(label, sizeof label, fmt, hi);
  int lw = oled.getStrWidth(label);
  oled.setDrawColor(0);
  oled.drawBox(x + 1, y + 1, lw + 2, 7);
  oled.setDrawColor(1);
  oled.drawStr(x + 2, y + 7, label);
  snprintf(label, sizeof label, fmt, lo);
  lw = oled.getStrWidth(label);
  oled.setDrawColor(0);
  oled.drawBox(x + 1, y + h - 8, lw + 2, 7);
  oled.setDrawColor(1);
  oled.drawStr(x + 2, y + h - 2, label);
}

int uiBigFont(const char *text, int maxW) {
  static const uint8_t *const FONTS[] = {u8g2_font_logisoso32_tn, u8g2_font_logisoso28_tn,
                                         u8g2_font_logisoso22_tn, u8g2_font_logisoso16_tn};
  static const int HEIGHTS[] = {32, 28, 22, 16};
  for (int i = 0; i < 4; i++) {
    oled.setFont(FONTS[i]);
    if ((int)oled.getStrWidth(text) <= maxW || i == 3) return HEIGHTS[i];
  }
  return 16;
}

void uiHints(const char *text) {
  oled.setFont(FONT_TINY);
  if (!uiPortrait()) {
    uiCenter(uiH() - 1, text);
    return;
  }
  char parts[4][UI_LINE_MAX + 1];
  int n = 0;
  for (const char *p = text; *p && n < 4;) {
    const char *gap = strstr(p, "  ");
    char seg[UI_LINE_MAX + 1];
    size_t len = gap ? (size_t)(gap - p) : strlen(p);
    strlcpy(seg, p, min(len, (size_t)UI_LINE_MAX) + 1);
    n += uiWrap(seg, uiW(), parts + n, 4 - n);
    p += len;
    while (*p == ' ') p++;
  }
  for (int i = 0; i < n; i++) uiCenter(uiH() - 1 - (n - 1 - i) * 7, parts[i]);
}

// Key sounds are skipped while a melody plays (sound.h), so they don't cut it off.
void uiClick() {
  if (settings.sound && !soundPlaying()) beep(BUZZER_HZ, 4);
}

void uiSelect() {
  if (settings.haptics) digitalWrite(PIN_VIB_MOTOR, HIGH);
  if (settings.sound && !soundPlaying()) {
    beep(BUZZER_HZ * 3 / 4, 25);
  } else {
    delay(25);
  }
  digitalWrite(PIN_VIB_MOTOR, LOW);
}

void uiBack() {
  if (settings.sound && !soundPlaying()) beep(BUZZER_HZ / 2, 25);
}

void uiAlert() {
  for (int i = 0; i < 2; i++) {
    digitalWrite(PIN_VIB_MOTOR, HIGH);
    beep(BUZZER_HZ, 70);
    digitalWrite(PIN_VIB_MOTOR, LOW);
    delay(60);
  }
}

void uiPowerOff() {
  if (!settings.sound) return;
  beep(BUZZER_HZ, 80);
  delay(60);
  beep(BUZZER_HZ / 2, 200);
}

// Settings > Message sound plays in the background; Vibrate buzzes the motor
// twice even with Vibration off (it's the only alert left).
void uiMessageAlert() {
  bool silent = settings.msgSound == MSG_VIBRATE;
  if (settings.haptics || silent) vibrate(silent ? 120 : 60);
  if (silent) {
    delay(100);
    vibrate(120);
  }
  soundMessage(settings.msgSound);
}

void uiPlainText(char *dst, size_t cap, const char *utf8) {
  const uint8_t *p = (const uint8_t *)utf8;
  size_t o = 0;
  while (*p && o + 1 < cap) {
    uint32_t c = *p++;
    if (c >= 0x80 && c < 0xC0) {  // a stray continuation byte
      dst[o++] = '?';
      continue;
    }
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (extra) {
      c &= 0x3F >> extra;
      for (int i = 0; i < extra && (*p & 0xC0) == 0x80; i++) c = c << 6 | (*p++ & 0x3F);
    }
    dst[o++] = c < 0x20 ? ' ' : c <= 0xFF ? (char)c : '?';
  }
  dst[o] = 0;
}
