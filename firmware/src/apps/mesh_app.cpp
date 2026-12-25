// Mesh: messages, a new message (quick replies or a character wheel), the
// nodes heard, and the radio's status.
//
// Lever: CW / CCW = move; push = open / send; hold = back.
#include <Arduino.h>
#include <TinyGPSPlus.h>
#include <math.h>
#include <time.h>
#include "apps.h"
#include "beacon.h"
#include "ble.h"
#include "clock.h"
#include "display.h"
#include "input.h"
#include "mesh.h"
#include "../mesh/lora.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"

namespace {

// Sizes follow the orientation (uiW() / uiH()): landscape lists have one-line
// rows of 10 px; portrait lists 11 px, or 19 px with a second line for the
// details (time, long name, status) that sit on the right in landscape.
constexpr int LINE_CHARS = 25;  // FONT_SMALL across 128 px; 12 across 64
constexpr size_t TEXT_MAX = 200;
int listRowH = 10;  // set by listFrame() for the rows drawn after it

int lineChars() { return uiW() / 5; }

const char *const QUICK[] = {"OK", "Yes", "No", "On my way", "Where are you?", "Running late", "All good here",
                             "Need help!", "Type a message..."};
constexpr int QUICK_COUNT = sizeof QUICK / sizeof QUICK[0];  // the last one opens the wheel

// "5m", "3h" ago for things heard this session, else the local time if known.
void agoText(char *buf, size_t len, uint32_t atMs, uint32_t unixTime) {
  buf[0] = 0;
  if (atMs) {
    uint32_t s = (millis() - atMs) / 1000;
    if (s < 60) snprintf(buf, len, "now");
    else if (s < 3600) snprintf(buf, len, "%lum", (unsigned long)(s / 60));
    else if (s < 86400) snprintf(buf, len, "%luh", (unsigned long)(s / 3600));
    else snprintf(buf, len, "%lud", (unsigned long)(s / 86400));
  } else if (unixTime && clockValid()) {
    time_t t = unixTime + settings.tzMinutes * 60;
    struct tm tm;
    gmtime_r(&t, &tm);
    clockFormat(buf, len, tm, false);
  }
}

const char *statusText(MsgStatus s) {
  switch (s) {
    case MsgStatus::Queued: return "sending";
    case MsgStatus::Sent: return "sent";
    case MsgStatus::Relayed: return "relayed";
    case MsgStatus::Delivered: return "delivered";
    case MsgStatus::Failed: return "not delivered";
    default: return "";
  }
}

// Selection bar and scrollbar of a list; the rows are drawn by the caller
// with rowText(). twoLine: portrait rows get a second line. Returns how many
// rows fit.
int listFrame(int count, int sel, int &scroll, bool twoLine = false) {
  int top = uiTop(), w = uiW();
  listRowH = !uiPortrait() ? 10 : twoLine ? 19 : 11;
  int rows = (uiH() - top - 1) / listRowH;
  if (sel < scroll) scroll = sel;
  if (sel >= scroll + rows) scroll = sel - rows + 1;
  if (count) oled.drawBox(0, top + (sel - scroll) * listRowH, w - 3, listRowH);
  if (count > rows) {
    int track = rows * listRowH;
    int h = max(4, track * rows / count);
    oled.drawVLine(w - 1, top, track);
    oled.drawBox(w - 2, top + (track - h) * scroll / (count - rows), 2, h);
  }
  return rows;
}

// Landscape: text, and `right` at the right edge. Portrait two-line rows: text
// (cut to fit) over `sub` on the left, with `right` beside the text; without
// `sub`, `right` goes to the second line.
void rowText(int row, bool selected, const char *text, const char *right = nullptr, const char *sub = nullptr) {
  int y = uiTop() + row * listRowH + 8, w = uiW();
  oled.setDrawColor(selected ? 0 : 1);
  oled.setFont(FONT_SMALL);
  if (!uiPortrait()) {
    if (right) uiRight(123, y, right);
    oled.drawStr(2, y, text);
    oled.setDrawColor(1);
    return;
  }
  bool twoLine = listRowH > 11;
  char first[48], second[48];
  int rightW = 0;
  if (right && (sub || !twoLine)) {
    oled.setFont(FONT_TINY);
    rightW = oled.getStrWidth(right) + 3;
    uiRight(w - 4, y, right);
    oled.setFont(FONT_SMALL);
  }
  strlcpy(first, text, sizeof first);
  uiClip(first, w - 6 - rightW);
  oled.drawStr(2, y, first);
  const char *line2 = sub ? sub : right;
  if (twoLine && line2) {
    oled.setFont(FONT_TINY);
    strlcpy(second, line2, sizeof second);
    uiClip(second, w - 7);
    if (sub) oled.drawStr(2, y + 8, second);
    else uiRight(w - 4, y + 8, second);
  }
  oled.setDrawColor(1);
}

// Moves a selection with the lever; true when the current item was picked.
bool listInput(Event e, int &sel, int count) {
  if (e == Event::Down && count) {
    sel = (sel + 1) % count;
    uiClick();
  } else if (e == Event::Up && count) {
    sel = (sel + count - 1) % count;
    uiClick();
  }
  return e == Event::Select && count;
}

// "To everyone" on the primary channel, "To #MeshTW" on another, "To ALC" direct.
void destinationTitle(char *buf, size_t len, uint32_t to, int channel) {
  char name[12];
  if (to != MESH_BROADCAST) snprintf(buf, len, "To %s", meshNodeName(to, name, sizeof name));
  else if (channel == 0) snprintf(buf, len, "To everyone");
  else snprintf(buf, len, "To #%s", meshChannelName(channel));
}

// Who a message is from, for the list: "ALC", "ALC#Mesh" (another channel),
// "ALC dm" (to us), "You>ALC" (ours, direct).
void messageWho(char *buf, size_t len, const MeshMessage &m) {
  char from[12], to[12];
  meshNodeName(m.from, from, sizeof from);
  if (m.to == MESH_BROADCAST && m.channel == 0) snprintf(buf, len, "%s", from);
  else if (m.to == MESH_BROADCAST) snprintf(buf, len, "%s#%.4s", from, meshChannelName(m.channel));
  else if (m.from == meshNodeNum()) snprintf(buf, len, "You>%s", meshNodeName(m.to, to, sizeof to));
  else snprintf(buf, len, "%s dm", from);
}

bool readyToSend() {
  if (meshActive()) return true;
  uiToast(!settings.meshOn ? "Mesh radio is off" : settings.region ? "Radio error" : "Choose a LoRa region");
  return false;
}

bool send(const char *text, uint32_t to, int channel) {
  if (!meshSendText(text, to, channel)) {
    uiToast("Busy, try again");
    return false;
  }
  uiSelect();
  uiToast("Sending");
  return true;
}

// Greedy word wrap of Latin-1 text into lines of `chars` (at most LINE_CHARS).
int wrap(const char *text, char lines[][LINE_CHARS + 1], int maxLines, int chars) {
  int n = 0;
  const char *p = text;
  while (*p && n < maxLines) {
    while (*p == ' ') p++;
    size_t len = strlen(p);
    size_t take = len;
    if (len > (size_t)chars) {
      take = chars;
      while (take && p[take] != ' ') take--;
      if (!take) take = chars;  // one long word: cut it
    }
    memcpy(lines[n], p, take);
    lines[n][take] = 0;
    n++;
    p += take;
  }
  return n;
}

// ---- the character wheel ----

const char *const SETS[] = {"abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789.,?!'-:;()@#/+=&"};
constexpr int SET_COUNT = 3;
const char *const SPECIAL_NAMES[] = {"space", "delete", "next: ABC", "send"};
const char SPECIAL_GLYPHS[] = {'_', '<', '^', '>'};
constexpr int SPECIALS = 4;

const char *keyHint(int set, int special) {
  if (special == 2) return set == 0 ? "next: ABC" : set == 1 ? "next: 123" : "next: abc";
  return SPECIAL_NAMES[special];
}

// Portrait: four lines of text, then the wheel turning top to bottom (the way
// the lever moves), five keys with the middle one picked.
void drawKeyboardTall(const char *text, size_t len, int set, int pos) {
  int w = uiW(), h = uiH(), chars = strlen(SETS[set]), count = chars + SPECIALS;
  int cpl = lineChars(), lines = 4;
  size_t span = lines * cpl - 1;
  size_t from = len > span ? len - span : 0;
  char shown[4 * LINE_CHARS + 2];
  snprintf(shown, sizeof shown, "%s_", text + from);
  oled.setFont(FONT_SMALL);
  for (int i = 0; i < lines && (size_t)(i * cpl) < strlen(shown); i++) {
    char line[LINE_CHARS + 1];
    strlcpy(line, shown + i * cpl, cpl + 1);
    oled.drawStr(0, uiTop() + 8 + i * 9, line);
  }
  const int cy = 88, step = 12;
  oled.setFont(FONT_BODY);
  for (int k = -2; k <= 2; k++) {
    int i = (pos + k + count) % count;
    char key[2] = {i < chars ? SETS[set][i] : SPECIAL_GLYPHS[i - chars], 0};
    int y = cy + k * step;
    if (k == 0) {
      oled.drawRBox(w / 2 - 8, y - 8, 16, 13, 2);
      oled.setDrawColor(0);
    }
    oled.drawStr(w / 2 - 3, y + 3, key);
    oled.setDrawColor(1);
  }
  oled.setFont(FONT_TINY);
  int special = pos - chars;
  oled.drawStr(0, h - 1, special >= 0 ? keyHint(set, special) : "push: add");
  char counter[12];
  snprintf(counter, sizeof counter, "%u/%u", (unsigned)len, (unsigned)TEXT_MAX);
  uiRight(w, h - 8, counter);
}

// True if the message was sent.
bool keyboard(uint32_t to, int channel) {
  char text[TEXT_MAX + 1] = "";
  size_t len = 0;
  int set = 0, pos = 0;
  char title[24];
  destinationTitle(title, sizeof title, to, channel);
  while (true) {
    int chars = strlen(SETS[set]);
    int count = chars + SPECIALS;
    Event e = inputPoll();
    if (e == Event::Down) {
      pos = (pos + 1) % count;
      uiClick();
    } else if (e == Event::Up) {
      pos = (pos + count - 1) % count;
      uiClick();
    } else if (e == Event::Back) {
      if (!len || uiConfirm("Message", "Throw it away?")) return false;
    } else if (e == Event::Select) {
      int special = pos - chars;  // < 0: a character key
      if (special < 0 || special == 0) {
        if (len < TEXT_MAX) text[len++] = special < 0 ? SETS[set][pos] : ' ';
        text[len] = 0;
        uiClick();
      } else if (special == 1) {
        if (len) text[--len] = 0;
        uiClick();
      } else if (special == 2) {
        set = (set + 1) % SET_COUNT;
        pos = strlen(SETS[set]) + 2;  // stay on this key in the new set
        uiClick();
      } else if (len && readyToSend() && send(text, to, channel)) {
        return true;
      }
    }

    oled.clearBuffer();
    uiHeader(title);
    if (uiPortrait()) {
      drawKeyboardTall(text, len, set, pos);
      uiSend();
      delay(15);
      continue;
    }
    // The end of the text, two lines, with a cursor
    oled.setFont(FONT_SMALL);
    char shown[2 * LINE_CHARS + 1];
    size_t from = len > 2 * LINE_CHARS - 1 ? len - (2 * LINE_CHARS - 1) : 0;
    snprintf(shown, sizeof shown, "%s_", text + from);
    char line[LINE_CHARS + 1];
    strlcpy(line, shown, sizeof line);
    oled.drawStr(0, 21, line);
    if (strlen(shown) > LINE_CHARS) oled.drawStr(0, 30, shown + LINE_CHARS);
    // The wheel: nine keys, the middle one picked
    oled.setFont(FONT_BODY);
    for (int k = -4; k <= 4; k++) {
      int i = (pos + k + count) % count;
      char key[2] = {i < chars ? SETS[set][i] : SPECIAL_GLYPHS[i - chars], 0};
      int x = 64 + k * 14;
      if (k == 0) {
        oled.drawRBox(x - 7, 34, 14, 15, 2);
        oled.setDrawColor(0);
      }
      oled.drawStr(x - 3, 45, key);
      oled.setDrawColor(1);
    }
    oled.setFont(FONT_TINY);
    int special = pos - chars;
    oled.drawStr(0, 63, special >= 0 ? (special == 2 ? (set == 0 ? "next: ABC" : set == 1 ? "next: 123" : "next: abc")
                                                     : SPECIAL_NAMES[special])
                                     : "push: add  hold: cancel");
    char counter[12];
    snprintf(counter, sizeof counter, "%u/%u", (unsigned)len, (unsigned)TEXT_MAX);
    uiRight(128, 63, counter);
    uiSend();
    delay(15);
  }
}

// Quick replies, or the wheel. True if something was sent.
bool compose(uint32_t to, int channel = 0) {
  if (!readyToSend()) return false;
  int sel = 0, scroll = 0;
  char title[24];
  destinationTitle(title, sizeof title, to, channel);
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) return false;
    if (listInput(e, sel, QUICK_COUNT)) {
      if (sel == QUICK_COUNT - 1) {
        if (keyboard(to, channel)) return true;
      } else if (send(QUICK[sel], to, channel)) {
        return true;
      }
    }
    oled.clearBuffer();
    uiHeader(title);
    int rows = listFrame(QUICK_COUNT, sel, scroll);
    for (int r = 0; r < rows && scroll + r < QUICK_COUNT; r++) rowText(r, scroll + r == sel, QUICK[scroll + r]);
    uiSend();
    delay(15);
  }
}

// Which channel to send to everyone on, when there's more than one; -1 = back.
int pickChannel() {
  int count = meshChannelCount();
  if (count <= 1) return 0;
  int sel = 0, scroll = 0;
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) return -1;
    if (listInput(e, sel, count)) return sel;
    oled.clearBuffer();
    uiHeader("Send on");
    int rows = listFrame(count, sel, scroll, true);
    for (int r = 0; r < rows && scroll + r < count; r++) {
      int i = scroll + r;
      if (uiPortrait()) {
        rowText(r, i == sel, meshChannelName(i), nullptr, i == 0 ? "everyone" : nullptr);
        continue;
      }
      char row[32];
      snprintf(row, sizeof row, "%s%s", meshChannelName(i), i == 0 ? " (everyone)" : "");
      rowText(r, i == sel, row);
    }
    uiSend();
    delay(15);
  }
}

// ---- messages ----

void showMessage(int index) {
  meshMarkRead(index);
  int scroll = 0;
  while (true) {
    const MeshMessage &m = meshMessageAt(index);
    bool mine = m.from == meshNodeNum();
    bool tall = uiPortrait();
    int visible = tall ? 8 : 4;
    char plain[TEXT_MAX + 1], lines[24][LINE_CHARS + 1];
    uiPlainText(plain, sizeof plain, m.text);
    int n = wrap(plain, lines, 24, tall ? lineChars() : LINE_CHARS);
    int maxScroll = max(0, n - visible);
    scroll = min(scroll, maxScroll);  // the orientation may have changed

    Event e = inputPoll();
    if (e == Event::Back) return;
    if (e == Event::Down && scroll < maxScroll) scroll++;
    if (e == Event::Up && scroll > 0) scroll--;
    if (e == Event::Select && !mine) {
      // Reply where it came from: the same channel, or the sender directly
      compose(m.to == MESH_BROADCAST ? MESH_BROADCAST : m.from, m.channel);
      return;
    }

    char from[12], to[12], title[32], meta[40], when[12];
    meshNodeName(m.from, from, sizeof from);
    meshNodeName(m.to, to, sizeof to);
    snprintf(title, sizeof title, "%s > %s", from,
             m.to == MESH_BROADCAST ? meshChannelName(m.channel) : m.to == meshNodeNum() ? "you" : to);
    agoText(when, sizeof when, m.atMs, m.time);
    if (mine) snprintf(meta, sizeof meta, "%s  %s", when, statusText(m.status));
    else if (m.hops >= 0) snprintf(meta, sizeof meta, "%s  %.1f dB  %d hop%s", when, m.snr, m.hops, m.hops == 1 ? "" : "s");
    else snprintf(meta, sizeof meta, "%s  %.1f dB", when, m.snr);

    oled.clearBuffer();
    uiHeader(title);
    oled.setFont(FONT_SMALL);
    int textY = uiTop() + 9;
    for (int i = 0; i < visible && scroll + i < n; i++) oled.drawStr(0, textY + i * 9, lines[scroll + i]);
    oled.setFont(FONT_TINY);
    int w = uiW(), h = uiH();
    if (tall) {  // when, then the signal (or our status), then the hint
      char a[24], b[24];
      if (mine) {
        snprintf(a, sizeof a, "%s", when);
        snprintf(b, sizeof b, "%s", statusText(m.status));
      } else {
        snprintf(a, sizeof a, "%s  %.1f dB", when, m.snr);
        if (m.hops >= 0) snprintf(b, sizeof b, "%d hop%s", m.hops, m.hops == 1 ? "" : "s");
        else b[0] = 0;
      }
      oled.drawStr(0, h - 16, a);
      oled.drawStr(0, h - 9, b);
      if (!mine) uiRight(w, h - 1, "push: reply");
    } else {
      oled.drawStr(0, 63, meta);
      if (!mine) uiRight(128, 63, "push: reply");
    }
    if (maxScroll) {
      int track = visible * 9;
      int bh = max(4, track * visible / n);
      oled.drawBox(w - 2, uiTop() + 1 + (track - bh) * scroll / maxScroll, 2, bh);
    }
    uiSend();
    delay(20);
  }
}

void messages() {
  int sel = 0, scroll = 0;
  while (true) {
    int count = meshMessageCount();
    if (sel >= count) sel = max(0, count - 1);
    Event e = inputPoll();
    if (e == Event::Back) return;
    if (listInput(e, sel, count)) showMessage(sel);

    oled.clearBuffer();
    uiHeader("Messages");
    if (!count) {
      oled.setFont(FONT_SMALL);
      uiCenter(uiPortrait() ? 60 : 36, uiPortrait() ? "No messages" : "No messages yet");
    }
    int rows = listFrame(count, sel, scroll, true);
    for (int r = 0; r < rows && scroll + r < count; r++) {
      const MeshMessage &m = meshMessageAt(scroll + r);
      char who[24], plain[40], row[48], when[12];
      messageWho(who, sizeof who, m);
      uiPlainText(plain, sizeof plain, m.text);
      if (uiPortrait()) {  // who and when, the text under them
        agoText(when, sizeof when, m.atMs, m.time);
        snprintf(row, sizeof row, "%s%s", m.unread ? "*" : "", who);
        rowText(r, scroll + r == sel, row, when, plain);
        continue;
      }
      snprintf(row, sizeof row, "%s%s: %s", m.unread ? "*" : "", who, plain);
      row[19] = 0;  // leave room for the time
      agoText(when, sizeof when, m.atMs, m.time);
      rowText(r, scroll + r == sel, row, when);
    }
    uiSend();
    delay(20);
  }
}

// ---- nodes ----

void showNode(uint32_t num) {
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) return;
    if (e == Event::Select) {
      compose(num);
      return;
    }
    const MeshNode *n = meshFindNode(num);
    if (!n) return;
    char l[4][40], name[40], when[12], hops[12] = "? hops";
    uiPlainText(name, sizeof name, n->hasUser ? n->longName : "Unknown node");
    if (n->hops >= 0) snprintf(hops, sizeof hops, "%d hop%s", n->hops, n->hops == 1 ? "" : "s");
    snprintf(l[0], 40, "!%08lx  %s%s", (unsigned long)n->num, hops, n->viaMqtt ? " MQTT" : "");
    agoText(when, sizeof when, n->heardMs, n->heardTime);
    snprintf(l[1], 40, "%.1f dB  %d dBm  %s%s", n->snr, n->rssi, when, n->heardMs && strcmp(when, "now") ? " ago" : "");
    if (n->battery > 100) snprintf(l[2], 40, "Battery: powered");
    else if (n->battery) snprintf(l[2], 40, "Battery %u%%  %.2f V", n->battery, n->voltage);
    else snprintf(l[2], 40, "Battery unknown");
    l[3][0] = 0;
    if (n->hasPos) {
      double lat = n->lat / 1e7, lon = n->lon / 1e7, myLat, myLng;
      float myAlt;
      if (meshOwnPosition(myLat, myLng, myAlt)) {  // our GPS fix, or the fixed position
        double d = TinyGPSPlus::distanceBetween(myLat, myLng, lat, lon);
        const char *dir = TinyGPSPlus::cardinal(TinyGPSPlus::courseTo(myLat, myLng, lat, lon));
        if (d < 1000) snprintf(l[3], 40, "%.0f m %s", d, dir);
        else snprintf(l[3], 40, "%.1f km %s", d / 1000, dir);
      } else {
        snprintf(l[3], 40, "%.4f, %.4f", lat, lon);
      }
    }

    oled.clearBuffer();
    uiHeader(n->hasUser ? n->shortName : "Node");
    oled.setFont(FONT_BOLD);
    if (uiPortrait()) {  // the long name wrapped, then each detail on its own line
      char nl[2][UI_LINE_MAX + 1];
      int k = uiWrap(name, uiW(), nl, 2), y = uiTop() + 10;
      for (int i = 0; i < k; i++, y += 11) oled.drawStr(0, y, nl[i]);
      const char *details[4] = {l[0], l[1], l[2], l[3]};
      uiLines(details, 4, y, uiH() - 10);
    } else {
      oled.drawStr(0, 23, name);
      oled.setFont(FONT_SMALL);
      for (int i = 0; i < 4; i++) oled.drawStr(0, 32 + i * 8, l[i]);
    }
    oled.setFont(FONT_TINY);
    uiRight(uiW(), uiH() - 1, "push: message");
    uiSend();
    delay(50);
  }
}

void nodes() {
  int sel = 0, scroll = 0;
  while (true) {
    int count = meshNodeCount();
    if (sel >= count) sel = max(0, count - 1);
    Event e = inputPoll();
    if (e == Event::Back) return;
    if (listInput(e, sel, count)) showNode(meshNodeAt(sel).num);

    oled.clearBuffer();
    uiHeader("Nodes");
    if (!count) {
      oled.setFont(FONT_SMALL);
      uiCenter(uiPortrait() ? 60 : 36, uiPortrait() ? "None heard" : "None heard yet");
    }
    int rows = listFrame(count, sel, scroll, true);
    for (int r = 0; r < rows && scroll + r < count; r++) {
      const MeshNode &n = meshNodeAt(scroll + r);
      char name[12], longName[24], row[40], when[12];
      meshNodeName(n.num, name, sizeof name);
      uiPlainText(longName, sizeof longName, n.hasUser ? n.longName : "");
      if (uiPortrait()) {  // short name and when, the long name under them
        agoText(when, sizeof when, n.heardMs, n.heardTime);
        rowText(r, scroll + r == sel, name, when, longName);
        continue;
      }
      snprintf(row, sizeof row, "%-4s %s", name, longName);
      row[18] = 0;
      agoText(when, sizeof when, n.heardMs, n.heardTime);
      rowText(r, scroll + r == sel, row, when);
    }
    uiSend();
    delay(20);
  }
}

// ---- status ----

// Mesh status, and (push) the receiver's diagnostics.
void status() {
  bool radioPage = false;
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) return;
    if (e == Event::Select) {
      radioPage = !radioPage;
      uiClick();
    }
    const MeshStats &s = meshStats();
    char l[5][40];
    if (radioPage) {
      const LoraDiag &d = loraDiag();
      // echo / to us > 0 proves other nodes hear our transmissions
      snprintf(l[0], 40, "%s echo %lu  to us %lu", d.tcxo ? "TCXO" : "XTAL!", (unsigned long)s.echoes,
               (unsigned long)s.toUs);
      snprintf(l[1], 40, "pre %lu  hdr %lu  hdrErr %lu", (unsigned long)d.preambles, (unsigned long)d.headers,
               (unsigned long)d.headerErrs);
      snprintf(l[2], 40, "pkts %lu  crc %lu  ok %lu", (unsigned long)d.rxDone, (unsigned long)d.crcErrs,
               (unsigned long)s.rx);
      snprintf(l[3], 40, "RSSI now %.0f dBm", d.rssiNow);
      snprintf(l[4], 40, "30 s: floor %.0f peak %.0f", d.rssiFloor, d.rssiPeak);
      oled.clearBuffer();
      uiHeader("Mesh radio");
      const char *text[5] = {l[0], l[1], l[2], l[3], l[4]};
      uiLines(text, 5, uiTop() + 9, uiH() - 1);
      uiSend();
      delay(100);
      continue;
    }
    snprintf(l[0], 40, "!%08lx  %s", (unsigned long)meshNodeNum(), meshShortName());
    if (meshActive()) snprintf(l[1], 40, "%s %s %.3f", meshRegionName(), meshPresetName(), meshFrequency());
    else snprintf(l[1], 40, "%s", meshStatus());
    snprintf(l[2], 40, "rx %lu  tx %lu  relayed %lu", (unsigned long)s.rx, (unsigned long)s.tx,
             (unsigned long)s.relayed);
    snprintf(l[3], 40, "air %.1f%%  channel %.1f%%", s.airUtilTx, s.chUtil);
    if (bluetoothOn()) {
      snprintf(l[4], 40, "BT PIN %06lu%s", (unsigned long)blePin(), bleConnected() ? "  linked" : "");
    } else {
      snprintf(l[4], 40, "Bluetooth off");
    }
    oled.clearBuffer();
    uiHeader("Mesh status");
    const char *text[5] = {l[0], l[1], l[2], l[3], l[4]};
    uiLines(text, 5, uiTop() + 9, uiH() - 1);
    uiSend();
    delay(100);
  }
}

}  // namespace

void appMesh() {
#if STATION
  enum { MESSAGES, NEW, NODES, STATUS, COUNT, BEACON };  // no beacon mode on the stationary node
#else
  enum { MESSAGES, NEW, NODES, STATUS, BEACON, COUNT };
#endif
  int sel = 0, scroll = 0;
  while (true) {
    Event e = inputPoll();
    if (e == Event::Back) return;
    if (listInput(e, sel, COUNT)) {
      uiSelect();
      if (sel == MESSAGES) messages();
      else if (sel == NEW) {
        int channel = pickChannel();
        if (channel >= 0) compose(MESH_BROADCAST, channel);
      }
      else if (sel == NODES) nodes();
      else if (sel == STATUS) status();
      else if (uiConfirm("Beacon mode", "Sleep and beacon?")) beaconStart();  // returns only if refused
    }
    char unread[12], nodeCount[8];
    int u = meshUnread();
    if (u) snprintf(unread, sizeof unread, "%d new", u);
    else snprintf(unread, sizeof unread, "%d", meshMessageCount());
    snprintf(nodeCount, sizeof nodeCount, "%d", meshNodeCount());

    oled.clearBuffer();
    uiHeader("Mesh");
    listFrame(COUNT, sel, scroll, true);
    rowText(0, sel == 0, "Messages", unread);
    rowText(1, sel == 1, "New message");
    rowText(2, sel == 2, "Nodes", nodeCount);
    rowText(3, sel == 3, "Status", meshStatus());
    if (COUNT > BEACON) {
      char every[8];
      snprintf(every, sizeof every, "%u min", beaconIntervalMin(settings.beaconInterval));
      rowText(4, sel == 4, "Beacon mode", every);
    }
    uiSend();
    delay(20);
  }
}
