#pragma once

#include <stddef.h>
#include <stdint.h>
#include <U8g2lib.h>
#include "display.h"
#include "icons.h"

// Shared look and feedback for all screens.

#define FONT_BODY  u8g2_font_6x10_tf     // what uiHeader() leaves selected
#define FONT_SMALL u8g2_font_5x7_tf
#define FONT_TINY  u8g2_font_4x6_tf
#define FONT_BOLD  u8g2_font_helvB08_tr
#define FONT_TITLE u8g2_font_helvB10_tr

// The screen in its current orientation: 128 x 64, or 64 x 128 in portrait
// (see display.h). Screens with a portrait layout size themselves from these.
inline int uiW() { return oled.getDisplayWidth(); }
inline int uiH() { return oled.getDisplayHeight(); }
inline bool uiPortrait() { return uiH() > uiW(); }

// Status bar: title, alarm / GPS icons, battery. In portrait it takes two
// lines (icons and battery, then the title).
void uiHeader(const char *title);
int uiTop();  // the first free row under uiHeader(): 13, or 23 in portrait

constexpr int UI_LINE_MAX = 40;
// Word wrap with the current font into lines at most `width` px wide; a word
// too long for a line is cut. Returns the number of lines.
int uiWrap(const char *text, int width, char lines[][UI_LINE_MAX + 1], int maxLines);
// Shortens text in place to fit `width` px with the current font, ending "..".
void uiClip(char *text, int width);
// Lines of FONT_SMALL from baseline y, 9 px apart. In portrait each line also
// breaks at its double spaces ("rx 3  tx 5") and wraps; if that runs past
// maxY, it uses FONT_TINY 7 px apart instead. Returns the next free baseline.
int uiLines(const char *const *text, int count, int y, int maxY);
// Selects the biggest number font (logisoso 32, 28, 22 or 16 px tall) that
// fits `text` in maxW px; returns its height.
int uiBigFont(const char *text, int maxW);
// Lever hints along the bottom in FONT_TINY: one centred line in landscape;
// in portrait the parts between double spaces stack upwards from the bottom.
void uiHints(const char *text);
void uiMessage(const char *title, const char *const *lines, int count);  // waits for a push
bool uiConfirm(const char *title, const char *question);  // push = yes, hold = no
void uiSend();                     // oled.sendBuffer(), with any toast drawn on top
void uiToast(const char *text, uint32_t ms = 1800);

void uiCenter(int y, const char *text);
void uiRight(int x, int y, const char *text);  // text ending at x
void uiDegree(int x, int y);                   // small degree ring, top-left at x, y
void uiIcon(int x, int y, const Icon &icon, int size = 16);  // scaled to size x size
void uiMiniIcon(int x, int y, const MiniIcon &icon);
void uiBattery(int x, int y, int percent, bool charging);  // 13 x 7
// The text beside it: "72%", or "USB" on a board without a battery
// (Settings > Battery: None).
void uiBatteryLabel(char *buf, size_t len);
void uiDots(int y, int count, int current);                // page indicator, centred
void uiBar(int x, int y, int w, int h, float frac);        // framed progress bar
// Line graph of n values, autoscaled; NAN values are gaps. Prints the range in
// the top-left corner using `fmt` (e.g. "%.1f").
void uiGraph(int x, int y, int w, int h, const float *values, int n, const char *fmt);

// Feedback, following Settings > Key sounds / Vibration
void uiClick();   // lever moved
void uiSelect();  // something opened or confirmed
void uiBack();
void uiAlert();   // needs attention (always sounds)
void uiPowerOff();  // switching off: Power off, Auto off, Battery empty
void uiMessageAlert();  // a mesh message arrived (sounds even with key sounds off)
// UTF-8 to what the _tf fonts can draw: ASCII and Latin-1 letters; anything
// else (emoji, CJK) becomes '?', control characters a space.
void uiPlainText(char *dst, size_t cap, const char *utf8);
