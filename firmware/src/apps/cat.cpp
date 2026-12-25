// Silly cat: an animated GIF dancing to a tune on the buzzer. The art and the
// tune aren't in the repository (they aren't ours to give away): make
// cat_assets.h from your own GIF and MIDI file with tools/cat_assets.py, and the
// app appears in the launcher. Without it this file compiles to nothing.
//
// Lever: push = music on / off, hold = back.
#if __has_include("cat_assets.h")
#include <Arduino.h>
#include <math.h>
#include "apps.h"
#include "cat_assets.h"
#include "display.h"
#include "input.h"
#include "power.h"
#include "sound.h"

namespace {

// A quaver, 6 x 7
const uint8_t NOTE_BITS[] = {0x08, 0x18, 0x28, 0x08, 0x0E, 0x0F, 0x06};

void drawNote(int x, int y) {
  for (int r = 0; r < 7; r++) {
    for (int c = 0; c < 6; c++) {
      if (NOTE_BITS[r] >> c & 1) oled.drawPixel(x + c, y + r);
    }
  }
}

// Notes drifting up a column (x0..x0+w) between yTop and yBottom.
void floatingNotes(int x0, int w, int yTop, int yBottom, int seed) {
  uint32_t t = millis();
  int range = yBottom - yTop;
  for (int k = 0; k < 3; k++) {
    int phase = (t / 25 + k * range / 3 + seed * 17) % range;
    int x = x0 + (w - 6) / 2 + (int)(sinf((t / 300.0f) + k * 2.1f + seed) * (w - 6) / 2);
    drawNote(x, yBottom - phase);
  }
}

}  // namespace

void appCat() {
  bool music = true;
  soundPlay(CAT_TUNE, CAT_TUNE_LEN, true);
  powerKeepAwake(true);
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) break;
    if (e == Event::Select) {
      music = !music;
      if (music) soundPlay(CAT_TUNE, CAT_TUNE_LEN, true);
      else soundStop();
    }
    if (music && !soundPlaying()) soundPlay(CAT_TUNE, CAT_TUNE_LEN, true);  // a beep cut it off

    int frame = (millis() / CAT_FRAME_MS) % CAT_FRAMES;
    int w = uiW(), h = uiH();
    oled.clearBuffer();
    if (uiPortrait()) {  // the cat on top, notes rising under it
      oled.setFont(FONT_BOLD);
      uiCenter(10, "silly cat");
      oled.drawXBM((w - CAT_W) / 2, 14, CAT_W, CAT_H, CAT_BITS[frame]);
      if (music) {
        floatingNotes(0, w / 2, 82, h - 8, 0);
        floatingNotes(w / 2, w / 2, 82, h - 8, 1);
      } else {
        oled.setFont(FONT_TINY);
        uiCenter(h - 2, "push: music");
      }
    } else {  // the cat in the middle, notes either side
      oled.drawXBM((w - CAT_W) / 2, 0, CAT_W, CAT_H, CAT_BITS[frame]);
      if (music) {
        floatingNotes(0, 28, 0, h - 8, 0);
        floatingNotes(w - 28, 28, 0, h - 8, 1);
      } else {
        oled.setFont(FONT_TINY);
        oled.drawStr(0, h - 8, "push:");
        oled.drawStr(0, h - 1, "music");
      }
    }
    uiSend();
    delay(15);
  }
  soundStop();
  powerKeepAwake(false);
}

#endif  // cat_assets.h
