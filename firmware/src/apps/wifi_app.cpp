// WiFi: joins the home network (or opens a hotspot) and serves the web page
// while this screen is open; leaving it switches WiFi off again.
//
// Lever: push = switch between home network and hotspot; hold = back (WiFi off).
#include <Arduino.h>
#include "apps.h"
#include "display.h"
#include "input.h"
#include "net.h"
#include "power.h"

namespace {

// Draws text from baseline y, wrapped to the screen in the given font (the
// smaller fonts take over if a single word is too wide); returns the next baseline.
bool wordsFit(const char *text) {
  char word[UI_LINE_MAX + 1];
  for (const char *p = text; *p;) {
    size_t len = strcspn(p, " ");
    if (len > UI_LINE_MAX || (len && (strlcpy(word, p, len + 1), (int)oled.getStrWidth(word) > uiW()))) return false;
    p += len;
    while (*p == ' ') p++;
  }
  return true;
}

int flow(int y, const uint8_t *font, const char *text, int step) {
  const uint8_t *fonts[] = {font, FONT_SMALL, FONT_TINY};
  for (const uint8_t *f : fonts) {
    oled.setFont(f);
    if (!wordsFit(text) && f != FONT_TINY) continue;
    char lines[3][UI_LINE_MAX + 1];
    int n = uiWrap(text, uiW(), lines, 3);
    for (int i = 0; i < n; i++, y += step) oled.drawStr(0, y, lines[i]);
    return y;
  }
  return y;
}

// Portrait: the same, stacked.
void drawTall(int progress) {
  int y = uiTop() + 9;
  if (progress >= 0) {
    y = flow(y + 8, FONT_BOLD, progress < 100 ? "Updating firmware" : "Restarting", 12);
    uiBar(2, y + 4, uiW() - 4, 8, progress / 100.0f);
    return;
  }
  if (netMode() == NetMode::Joining) {
    y = flow(y, FONT_SMALL, "Joining", 9);
    y = flow(y, FONT_BOLD, netSsid(), 11);
    flow(y + 4, FONT_SMALL, "(hotspot if that fails)", 9);
    return;
  }
  bool hotspot = netMode() == NetMode::Hotspot;
  y = flow(y, FONT_SMALL, hotspot ? "Hotspot" : "On", 9);
  y = flow(y, FONT_BOLD, netSsid(), 11);
  if (hotspot) {
    y = flow(y + 2, FONT_SMALL, "Password", 9);
    y = flow(y, FONT_BOLD, netHotspotPassword(), 11);
  }
  y = flow(y + 4, FONT_SMALL, "Open in a browser:", 9);
  y = flow(y, FONT_SMALL, "http://", 9);
  y = flow(y, FONT_BOLD, netAddress(), 11);
  if (!hotspot) flow(y + 2, FONT_SMALL, "or meshthingy.local", 9);
}

}  // namespace

void appWifi() {
  netAppOpen(true);
  if (netMode() == NetMode::Off) netStart(false);  // with WiFi: Always it's already on
  powerKeepAwake(true);  // light sleep would drop the connection
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) break;
    if (e == Event::Select) {
      bool toHome = netMode() == NetMode::Hotspot;
      if (toHome && !netHasHome()) {
        uiToast("Save a home WiFi on the page");
      } else {
        netStart(!toHome);
        uiSelect();
      }
    }
    netService();

    oled.clearBuffer();
    uiHeader("WiFi");
    char line[40];
    int progress = netUpdateProgress();
    oled.setFont(FONT_SMALL);
    if (uiPortrait()) {
      drawTall(progress);
    } else if (progress >= 0) {
      oled.setFont(FONT_BOLD);
      uiCenter(30, progress < 100 ? "Updating firmware" : "Restarting");
      uiBar(14, 38, 100, 8, progress / 100.0f);
    } else if (netMode() == NetMode::Joining) {
      snprintf(line, sizeof line, "Joining %s...", netSsid());
      oled.drawStr(0, 24, line);
      oled.drawStr(0, 34, "(hotspot if that fails)");
    } else {
      bool hotspot = netMode() == NetMode::Hotspot;
      snprintf(line, sizeof line, "%s %s", hotspot ? "Hotspot" : "On", netSsid());
      oled.drawStr(0, 22, line);
      if (hotspot) {
        snprintf(line, sizeof line, "Password %s", netHotspotPassword());
        oled.drawStr(0, 31, line);
      }
      oled.drawStr(0, hotspot ? 42 : 33, "Open in a browser:");
      oled.setFont(FONT_BOLD);
      snprintf(line, sizeof line, "http://%s", netAddress());
      oled.drawStr(0, hotspot ? 52 : 43, line);
      if (!hotspot) {
        oled.setFont(FONT_SMALL);
        oled.drawStr(0, 53, "or meshthingy.local");
      }
    }
    oled.setFont(FONT_TINY);
    uiRight(uiW(), uiH() - 1, netMode() == NetMode::Hotspot ? "push: home WiFi" : "push: hotspot");
    uiSend();
    delay(15);
  }
  powerKeepAwake(false);
  netAppOpen(false);  // off, or back to the home network with Settings > WiFi: Always
}
