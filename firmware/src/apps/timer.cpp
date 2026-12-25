// Countdown timer and stopwatch. Both keep running after backing out; the timer
// rings (buzzer + vibration) wherever you are, waking the board from sleep.
//
// Timer lever: CW / CCW = set, push = start / pause, hold = back.
// Stopwatch lever: push = start / stop, CW = lap (running) or reset (stopped), hold = back.
#include <Arduino.h>
#include <Preferences.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "pins.h"
#include "power.h"

namespace {

constexpr uint32_t RING_MS = 60000;  // give up ringing after a minute
constexpr uint32_t MAX_SET_S = 24 * 3600 - 1;
constexpr int MAX_LAPS = 30;

// Timer: idle (set), running (deadline) or paused (msLeft)
uint32_t setS = 0;
bool running = false, paused = false;
uint32_t deadline = 0, pausedLeft = 0;

// Stopwatch
bool swRunning = false;
uint32_t swStart = 0, swBanked = 0;
uint32_t laps[MAX_LAPS];
int lapCount = 0;

uint32_t loadSet() {
  Preferences prefs;
  prefs.begin("timer", true);
  uint32_t s = prefs.getUInt("set", 5 * 60);
  prefs.end();
  return s;
}

void saveSet() {
  Preferences prefs;
  prefs.begin("timer", false);
  prefs.putUInt("set", setS);
  prefs.end();
}

int step(uint32_t s, int dir) {
  // Finer steps for short times; going down, use the step of the range below
  uint32_t probe = dir < 0 && s > 0 ? s - 1 : s;
  if (probe < 60) return 5;
  if (probe < 600) return 30;
  if (probe < 3600) return 60;
  return 300;
}

void formatHms(char *buf, size_t len, uint32_t s) {
  if (s >= 3600) {
    snprintf(buf, len, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
  } else {
    snprintf(buf, len, "%lu:%02lu", s / 60, s % 60);
  }
}

uint32_t swElapsed() { return swBanked + (swRunning ? millis() - swStart : 0); }

void formatCentis(char *big, size_t blen, char *small, size_t slen, uint32_t ms) {
  uint32_t s = ms / 1000;
  if (s >= 3600) {
    snprintf(big, blen, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
  } else {
    snprintf(big, blen, "%lu:%02lu", s / 60, s % 60);
  }
  snprintf(small, slen, ".%02lu", ms / 10 % 100);
}

// Portrait: the time over its hundredths, then up to four laps (newest first).
void drawStopwatchTall(const char *big, const char *small, uint32_t ms) {
  int w = uiW();
  uiBigFont(big, w - 2);
  uiCenter(58, big);
  oled.setFont(FONT_BOLD);
  uiCenter(72, small);
  char t[16], c[8], line[24];
  for (int i = 0; i < 4 && i < lapCount; i++) {
    int n = lapCount - 1 - i;
    uint32_t split = laps[n] - (n ? laps[n - 1] : 0);
    formatCentis(t, sizeof t, c, sizeof c, split);
    int y = 88 + i * 9;
    oled.setFont(FONT_TINY);
    snprintf(line, sizeof line, "Lap %d", n + 1);
    oled.drawStr(0, y, line);
    oled.setFont(FONT_SMALL);
    snprintf(line, sizeof line, "%s%s", t, c);
    uiRight(w, y, line);
  }
  if (!lapCount) {
    uiHints(swRunning ? "push: stop   turn CW: lap" : ms ? "push: go on   turn CW: reset" : "push: start");
  }
}

}  // namespace

bool timerAlarmDue() { return running && (int32_t)(millis() - deadline) >= 0; }

uint32_t timerMsLeft() {
  if (!running) return 0;
  int32_t left = (int32_t)(deadline - millis());
  return left > 0 ? left : 1;
}

void timerRing() {
  DisplayLandscape landscape;  // it can ring over any screen
  running = false;
  Serial.println("Timer:   ringing");
  uint32_t start = millis(), lastBuzz = 0;
  char line[16];
  formatHms(line, sizeof line, setS);
  while (millis() - start < RING_MS) {
    bool flash = (millis() / 400) % 2;
    oled.clearBuffer();
    if (flash) oled.drawBox(0, 0, 128, 64);
    oled.setDrawColor(flash ? 0 : 1);
    uiIcon(4, 8, ICON_TIMER, 32);
    oled.setFont(FONT_TITLE);
    oled.drawStr(44, 26, "Time's up");
    oled.setFont(FONT_BOLD);
    oled.drawStr(44, 42, line);
    oled.setFont(FONT_SMALL);
    uiCenter(60, "push to stop");
    oled.setDrawColor(1);
    oled.sendBuffer();

    if (millis() - lastBuzz >= 1000) {
      lastBuzz = millis();
      for (int i = 0; i < 3; i++) {
        digitalWrite(PIN_VIB_MOTOR, HIGH);
        beep(BUZZER_HZ, 70);
        digitalWrite(PIN_VIB_MOTOR, LOW);
        delay(50);
      }
    }
    if (inputPoll() != Event::None) break;
    delay(20);
  }
  inputIgnoreUntilReleased();
}

bool stopwatchRunning() { return swRunning; }

void appTimer() {
  if (!setS) setS = loadSet();
  while (true) {
    Event e = inputPoll();
    switch (e) {
      case Event::Back:
        return;
      case Event::Select:
        if (running) {
          pausedLeft = timerMsLeft();
          running = false;
          paused = true;
        } else if (paused) {
          deadline = millis() + pausedLeft;
          running = true;
          paused = false;
        } else if (setS) {
          deadline = millis() + setS * 1000;
          running = true;
          saveSet();
        }
        uiSelect();
        break;
      case Event::Down:  // CW: longer
      case Event::Up:    // CCW: shorter
        if (running) break;
        if (paused) {  // turning a paused timer cancels it, back to setting
          paused = false;
          setS = (pausedLeft + 999) / 1000;
        }
        if (e == Event::Down) {
          setS = min(MAX_SET_S, setS + step(setS, 1) - setS % step(setS, 1));
        } else if (setS > 0) {
          uint32_t st = step(setS, -1);
          setS = setS % st ? setS - setS % st : setS - st;
        }
        uiClick();
        break;
      default:
        break;
    }

    char line[16];
    oled.clearBuffer();
    uiHeader("Timer");
    uint32_t leftMs = running ? timerMsLeft() : paused ? pausedLeft : setS * 1000;
    formatHms(line, sizeof line, (leftMs + 999) / 1000);
    bool show = !paused || (millis() / 500) % 2;
    float done = setS ? 1.0f - leftMs / (setS * 1000.0f) : 0;
    if (uiPortrait()) {  // the biggest digits that fit, centred, the bar under them
      int h = uiBigFont(line, uiW() - 2);
      if (show) uiCenter(62 + h / 2, line);
      if (running || paused) uiBar(4, 84, uiW() - 8, 6, done);
    } else {
      oled.setFont(u8g2_font_logisoso28_tn);
      if (show) uiCenter(44, line);
      if (running || paused) uiBar(8, 48, 112, 6, done);
    }
    uiHints(running ? "push: pause   runs in background"
            : paused ? "push: resume   turn: reset"
                     : "turn: set   push: start");
    uiSend();
    delay(50);
  }
}

void appStopwatch() {
  while (true) {
    switch (inputPoll()) {
      case Event::Back:
        return;
      case Event::Select:
        if (swRunning) {
          swBanked += millis() - swStart;
          swRunning = false;
        } else {
          swStart = millis();
          swRunning = true;
        }
        uiSelect();
        break;
      case Event::Down:  // CW: lap while running, reset while stopped
        if (swRunning) {
          if (lapCount < MAX_LAPS) laps[lapCount++] = swElapsed();
        } else {
          swBanked = 0;
          lapCount = 0;
        }
        uiClick();
        break;
      default:
        break;
    }

    char big[16], small[8], line[32];
    oled.clearBuffer();
    uiHeader("Stopwatch");
    uint32_t ms = swElapsed();
    formatCentis(big, sizeof big, small, sizeof small, ms);
    if (uiPortrait()) {
      drawStopwatchTall(big, small, ms);
      uiSend();
      delay(swRunning ? 30 : 60);
      continue;
    }
    oled.setFont(u8g2_font_logisoso24_tn);
    int w = oled.getStrWidth(big);
    oled.setFont(FONT_BOLD);
    int x = (128 - w - oled.getStrWidth(small)) / 2;
    oled.setFont(u8g2_font_logisoso24_tn);
    oled.drawStr(x, 38, big);
    oled.setFont(FONT_BOLD);
    oled.drawStr(x + w + 1, 38, small);

    // The last two laps, as split times
    oled.setFont(FONT_SMALL);
    for (int i = 0; i < 2 && i < lapCount; i++) {
      int n = lapCount - 1 - i;
      uint32_t split = laps[n] - (n ? laps[n - 1] : 0);
      formatCentis(big, sizeof big, small, sizeof small, split);
      snprintf(line, sizeof line, "Lap %d  %s%s", n + 1, big, small);
      uiCenter(48 + i * 8, line);
    }
    if (!lapCount) {
      oled.setFont(FONT_TINY);
      uiCenter(63, swRunning ? "push: stop   turn CW: lap"
                   : ms ? "push: go on   turn CW: reset" : "push: start");
    }
    uiSend();
    delay(swRunning ? 30 : 60);
  }
}
