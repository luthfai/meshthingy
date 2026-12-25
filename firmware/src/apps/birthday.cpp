// Birthday (Settings > Birthday, 8 Dec by default). On the day:
//   - the launcher shows a cake first in its list;
//   - the first time the board is on that day (remembered in RAM, so again
//     after a power-off) a greeting interrupts whatever is on screen:
//     push = open the cake, hold = close;
//   - the cake: Happy Birthday plays with the words on screen and the candles
//     (and the LED) lit; then "make a wish and blow": breath on the BME280
//     (humidity, or warmth) blows them out - or a push, if it won't notice;
//     then wishes, a new one per push.
//
// Lever: push = next, hold = back.
#include <Arduino.h>
#include <math.h>
#include <time.h>
#include "apps.h"
#include "clock.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "sound.h"

namespace {

const char *const WISHES[] = {
    "May this year bring you calm seas and strong signals.",
    "Wishing you a year of good friends and long-range links.",
    "May every message find its way to you.",
    "Here's to new adventures, clear skies and full batteries.",
    "May your days be sunny and your nights full of stars.",
    "Another trip around the sun: enjoy the ride!",
    "Wishing you laughter, cake, and no dropped messages.",
    "You make the world a little warmer. Happy birthday!",
    "May all your wishes come true - starting with this one.",
};
constexpr int WISH_COUNT = sizeof WISHES / sizeof WISHES[0];

const char *const LYRICS[] = {"Happy birthday to you", "Happy birthday to you", "Happy birthday, dear you",
                              "Happy birthday to you!"};
const int LYRIC_NOTES[] = {6, 6, 7, 6};  // notes per line of RTTTL_HAPPY_BIRTHDAY

constexpr float BLOW_RH = 4.0f;    // %RH over the resting level
constexpr float BLOW_C = 0.6f;     // or this much warmer
constexpr uint32_t PUSH_HINT_MS = 15000;
constexpr uint32_t SMOKE_MS = 1800;
constexpr uint32_t POPUP_MS = 60000;

int shownYday = -1, shownYear = -1;  // the day the greeting was shown (RAM only)

// The cake: 60 x 50 from (x, y): two tiers, three candles, flames when lit,
// smoke rising for a while after they go out.
void drawCake(int x, int y, bool lit, uint32_t outFor) {
  const int candles[] = {x + 16, x + 29, x + 42};
  // Plate and tiers
  oled.drawHLine(x - 2, y + 49, 64);
  oled.drawRFrame(x, y + 30, 60, 19, 2);
  oled.drawRFrame(x + 8, y + 16, 44, 15, 2);
  for (int i = 0; i < 60; i += 4) oled.drawPixel(x + 2 + i, y + 33 + (i / 4 % 2));    // icing wave
  for (int i = 0; i < 40; i += 6) oled.drawPixel(x + 12 + i, y + 22 + (i / 6 % 2) * 3);  // sprinkles
  for (int i = 0; i < 52; i += 8) oled.drawDisc(x + 6 + i, y + 41, 1);                  // dots
  for (int k = 0; k < 3; k++) {
    int cx = candles[k];
    oled.drawFrame(cx - 1, y + 6, 3, 10);
    oled.drawPixel(cx, y + 9);
    oled.drawPixel(cx, y + 13);
    oled.drawVLine(cx, y + 4, 2);  // wick
    if (lit) {
      int f = (millis() / 120 + k) % 3;  // flicker
      oled.drawDisc(cx, y + 1, 2);
      oled.drawTriangle(cx - 2, y + 1, cx + 2, y + 1, cx + (f - 1), y - 5 - (f == 1));
    } else if (outFor < SMOKE_MS) {
      int rise = outFor / 120;
      for (int s = 0; s < 4; s++) {
        int sy = y + 2 - rise - s * 3;
        if (sy > y - 14) oled.drawPixel(cx + (int)lroundf(sinf((sy + k) * 0.7f) * 1.5f), sy);
      }
    }
  }
}

// Text centred in rows from y, wrapped to the width; returns the next baseline.
int centredLines(const char *text, int y, int step, int maxLines = 4) {
  char lines[8][UI_LINE_MAX + 1];
  int n = uiWrap(text, uiW() - 2, lines, min(maxLines, 8));
  for (int i = 0; i < n; i++, y += step) uiCenter(y, lines[i]);
  return y;
}

void drawConfetti() {
  uint32_t t = millis() / 40;
  for (int k = 0; k < 14; k++) {
    int x = (k * 37 + 11) % uiW();
    int y = (int)((t + k * 23) % (uiH() + 10)) - 5;
    oled.drawPixel(x, y);
    if (k % 3 == 0) oled.drawPixel(x + 1, y);
  }
}

}  // namespace

bool birthdayToday() {
  struct tm now;
  return settings.bdayMonth && clockLocal(now) && now.tm_mon + 1 == settings.bdayMonth &&
         now.tm_mday == settings.bdayDay;
}

void appBirthday() {
  enum Phase { SINGING, BLOW, OUT, WISHES_SHOWN } phase = SINGING;
  // The song, parsed here so its notes outlive the call and the words can follow it
  static Note song[32];
  int notes = rtttlParse(RTTTL_HAPPY_BIRTHDAY, song, 32);
  uint32_t lineEnds[4], at = 0;
  for (int line = 0, n = 0; line < 4; line++) {
    for (int k = 0; k < LYRIC_NOTES[line] && n < notes; k++) at += song[n++].ms;
    lineEnds[line] = at;
  }
  soundPlay(song, notes);
  setLed(true);
  sensorsFastWeather(true);
  powerKeepAwake(true);
  uint32_t start = millis(), blowFrom = 0, outAt = 0;
  float baseRh = NAN, baseC = NAN;
  int wish = random(0, WISH_COUNT);

  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) break;
    uint32_t now = millis();

    // The resting humidity and temperature, while the candles burn
    const Readings &r = sensorsRead();
    if (r.bmeOk && phase <= BLOW) {
      if (isnan(baseRh)) {
        baseRh = r.humidity;
        baseC = r.tempC;
      }
      bool blown = phase == BLOW && (r.humidity - baseRh >= BLOW_RH || r.tempC - baseC >= BLOW_C);
      if (!blown) {  // follow slow drift, not a breath
        baseRh += (r.humidity - baseRh) * 0.02f;
        baseC += (r.tempC - baseC) * 0.02f;
      }
      if (blown) e = Event::Select;
    }

    if (phase == SINGING && (!soundPlaying() || e == Event::Select)) {
      soundStop();
      phase = BLOW;
      blowFrom = now;
    } else if (phase == BLOW && e == Event::Select) {
      phase = OUT;
      outAt = now;
      setLed(false);
      static const Note PUFF[] = {{900, 40}, {600, 50}, {400, 70}};
      soundPlay(PUFF, 3);
      if (settings.haptics) vibrate(60);
    } else if (phase == OUT && now - outAt > SMOKE_MS + 400) {
      phase = WISHES_SHOWN;
    } else if (phase == WISHES_SHOWN && e == Event::Select) {
      wish = (wish + 1) % WISH_COUNT;
      uiClick();
    }

    int w = uiW(), h = uiH();
    bool tall = uiPortrait();
    oled.clearBuffer();
    if (phase == WISHES_SHOWN) {
      drawConfetti();
      if (tall) {
        oled.setFont(FONT_BOLD);
        uiCenter(12, "Happy");
        uiCenter(24, "birthday!");
        oled.setFont(FONT_SMALL);
        centredLines(WISHES[wish], 42, 10, 7);
        oled.setFont(FONT_TINY);
        uiCenter(h - 1, "push: more");
      } else {
        oled.setFont(FONT_TITLE);
        uiCenter(13, "Happy birthday!");
        oled.setFont(FONT_BOLD);
        centredLines(WISHES[wish], 30, 11, 3);
        oled.setFont(FONT_TINY);
        uiCenter(h - 1, "push: another wish");
      }
    } else {
      // The words of the song, then what to do; the cake under them
      const char *say[2] = {"", ""};
      if (phase == SINGING) {
        uint32_t t = now - start;
        int line = 0;
        while (line < 3 && t >= lineEnds[line]) line++;
        say[0] = LYRICS[line];
      } else if (phase == BLOW) {
        bool hint = now - blowFrom > PUSH_HINT_MS;
        if (tall) {
          say[0] = "Make a wish...";
          say[1] = hint ? "and blow! (or push)" : "and blow on me!";
        } else {
          say[0] = hint ? "Blow on me! (or push)" : "Wish, then blow on me!";
        }
      } else {
        say[0] = "Yay!";
      }
      oled.setFont(FONT_BOLD);
      if (tall) {
        int y = centredLines(say[0], 12, 11, 3);
        if (*say[1]) centredLines(say[1], y, 11, 3);
        drawCake((w - 60) / 2, h - 52, phase <= BLOW, now - outAt);
      } else {
        char line[64];
        snprintf(line, sizeof line, "%s%s%s", say[0], *say[1] ? " " : "", say[1]);
        oled.setFont(oled.getStrWidth(line) <= w ? FONT_BOLD : FONT_SMALL);
        uiCenter(8, line);
        drawCake((w - 60) / 2, 14, phase <= BLOW, now - outAt);
      }
    }
    uiSend();
    delay(20);
  }
  soundStop();
  setLed(false);
  sensorsFastWeather(false);
  powerKeepAwake(false);
}

#ifdef HOST_BUILD
void birthdayForget() { shownYday = shownYear = -1; }  // the simulator shows it twice
#endif

// The once-a-day greeting, from powerService() (it may interrupt any screen).
void birthdayService() {
  static uint32_t checkedAt = 0;
  if (millis() - checkedAt < 1000 || chargeScreenShown()) return;
  checkedAt = millis();
  struct tm now;
  if (!birthdayToday() || !clockLocal(now) || (now.tm_yday == shownYday && now.tm_year == shownYear)) return;
  shownYday = now.tm_yday;
  shownYear = now.tm_year;

  Serial.println("Birthday: greeting");
  powerActivity();
  static const char JINGLE[] = "bday:d=4,o=6,b=140:8g.,16g,a,g,c7,2b";
  soundPlayRtttl(JINGLE);
  if (settings.haptics) vibrate(80);
  uint32_t start = millis();
  while (millis() - start < POPUP_MS) {
    Event e = inputPoll();
    if (e == Event::Back) break;
    if (e == Event::Select) {
      soundStop();
      appBirthday();
      break;
    }
    int w = uiW(), h = uiH();
    oled.clearBuffer();
    setLed((millis() / 400) % 2);
    if (uiPortrait()) {
      uiIcon((w - 32) / 2, 8, ICON_CAKE, 32);
      oled.setFont(FONT_BOLD);
      uiCenter(60, "Happy");
      uiCenter(74, "birthday!");
      oled.setFont(FONT_TINY);
      uiCenter(h - 8, "push: continue");
      uiCenter(h - 1, "hold: close");
    } else {
      uiIcon(4, 8, ICON_CAKE, 32);
      oled.setFont(FONT_TITLE);
      oled.drawStr(42, 24, "Happy");
      oled.drawStr(42, 40, "birthday!");
      oled.setFont(FONT_TINY);
      uiCenter(h - 1, "push: continue   hold: close");
    }
    oled.drawRFrame(0, 0, w, h, 4);
    uiSend();
    delay(20);
  }
  soundStop();
  setLed(false);
  inputIgnoreUntilReleased();
}
