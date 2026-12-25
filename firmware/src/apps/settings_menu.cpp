// Settings list. Changes apply straight away and are saved to NVS.
//
// Lever: CW / CCW = move; push = toggle, or edit (turn to change, push to keep);
// hold = back.
#include <Arduino.h>
#include "apps.h"
#include "ble.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "mesh.h"
#include "net.h"
#include "meshproto.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "sound.h"

namespace {

enum Item {
  BRIGHT, VOLUME, SCREEN, AUTO_OFF, MOTION, SENS, SOUND, HAPTIC, TZ, H24, GPS, FLIP, ROTATE, LEVER, CARE,
  BATTERY, MESH_ON, REGION, PRESET, SLOT, HOPS, POSITION, SHARE, ALERTS, MSG_SOUND, BIRTHDAY, BEACON_EVERY, BEACON_GPS, BLUETOOTH, WIFI, RESET, COUNT
};

const char *const LABELS[COUNT] = {
    "Brightness", "Volume", "Screen off", "Auto off", "Motion wake", "Sensitivity",
    "Key sounds", "Vibration", "Time zone", "24-hour clock", "GPS",
    "Flip screen", "Rotation", "Portrait lever", "Battery care", "Battery", "Mesh radio", "LoRa region", "Preset",
    "Freq slot", "Hop limit", "Position", "Share pos", "Mesh alerts", "Msg sound", "Birthday", "Beacon every", "Beacon GPS",
    "Bluetooth", "WiFi", "Reset all",
};

constexpr int ROW_H = 12;
constexpr int ROWS = 4;
constexpr int TOP = 13;
constexpr int ROW_H_TALL = 20;  // portrait: the label, then the value under it

bool *flag(int item) {
  switch (item) {
    case MOTION: return &settings.wakeOnMotion;
    case SOUND: return &settings.sound;
    case HAPTIC: return &settings.haptics;
    case H24: return &settings.clock24h;
    case FLIP: return &settings.flip;
    case LEVER: return &settings.leverSwap;
    case CARE: return &settings.chargeLimit;
    case BATTERY: return &settings.noBattery;
    case POSITION: return &settings.fixedPos;
    case WIFI: return &settings.wifiAlways;
    case MESH_ON: return &settings.meshOn;
    case BLUETOOTH: return &settings.bluetooth;
    default: return nullptr;
  }
}

// Birthday as one number to turn through: 0 = off, 1..366 = the days of a leap year.
const uint8_t MONTH_DAYS[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
const char *const MONTH_NAMES[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
int birthdayIndex() {
  if (!settings.bdayMonth) return 0;
  int n = settings.bdayDay;
  for (int m = 1; m < settings.bdayMonth; m++) n += MONTH_DAYS[m - 1];
  return n;
}
void setBirthdayIndex(int n) {
  settings.bdayMonth = 0;
  settings.bdayDay = 1;
  for (int m = 1; n > 0 && m <= 12; m++) {
    if (n <= MONTH_DAYS[m - 1]) {
      settings.bdayMonth = m;
      settings.bdayDay = n;
      return;
    }
    n -= MONTH_DAYS[m - 1];
  }
}

void valueText(int item, char *buf, size_t len) {
  if (item == LEVER) {
    snprintf(buf, len, settings.leverSwap ? "Swap" : "Normal");
    return;
  }
  if (item == BATTERY) {  // no battery = a stationary node on USB
    snprintf(buf, len, settings.noBattery ? "None" : "Fitted");
    return;
  }
  if (item == WIFI) {  // Always: on the home network all the time (no light sleep)
    snprintf(buf, len, settings.wifiAlways ? "Always" : "App only");
    return;
  }
  if (item == POSITION) {  // the fixed one is set on the web page or from the phone app
    snprintf(buf, len, settings.fixedPos ? "Fixed" : "GPS");
    return;
  }
  if (bool *f = flag(item)) {
    snprintf(buf, len, *f ? "On" : "Off");
    return;
  }
  switch (item) {
    case SCREEN: {
      uint16_t s = SCREEN_OFF_S[settings.screenOff];
      if (!s) snprintf(buf, len, "Never");
      else if (s < 60) snprintf(buf, len, "%u s", s);
      else snprintf(buf, len, "%u min", s / 60);
      break;
    }
    case AUTO_OFF: {
      uint16_t m = AUTO_OFF_MIN[settings.autoOff];
      if (!m) snprintf(buf, len, "Never");
      else if (m < 60) snprintf(buf, len, "%u min", m);
      else snprintf(buf, len, "%u h", m / 60);
      break;
    }
    case SENS: {
      static const char *const names[] = {"Low", "Medium", "High"};
      snprintf(buf, len, "%s", names[settings.motionSens]);
      break;
    }
    case TZ: {
      int m = settings.tzMinutes;
      if (!m) snprintf(buf, len, "UTC");
      else snprintf(buf, len, "UTC%c%d:%02d", m < 0 ? '-' : '+', abs(m) / 60, abs(m) % 60);
      break;
    }
    case GPS: {
      static const char *const names[] = {"Awake", "Always", "Off"};
      snprintf(buf, len, "%s", names[settings.gpsMode]);
      break;
    }
    case ROTATE: {
      static const char *const names[] = {"Landscape", "Portrait", "Auto"};
      snprintf(buf, len, "%s", names[settings.orientation]);
      break;
    }
    case REGION:
      snprintf(buf, len, "%s", mt::REGIONS[settings.region].name);
      break;
    case PRESET:
      snprintf(buf, len, "%s", mt::PRESETS[settings.preset].name);
      break;
    case SLOT: {
      const mt::Region &r = mt::REGIONS[settings.region];
      if (!settings.freqSlot || !settings.region) snprintf(buf, len, "Auto");
      else snprintf(buf, len, "%u %.3f", settings.freqSlot, mt::channelFrequency(r, mt::PRESETS[settings.preset], "", settings.freqSlot));
      break;
    }
    case HOPS:
      snprintf(buf, len, "%u", settings.hopLimit);
      break;
    case SHARE: {
      static const char *const names[] = {"Off", "Approx", "Exact"};
      snprintf(buf, len, "%s", names[settings.sharePos]);
      break;
    }
    case ALERTS: {
      static const char *const names[] = {"All", "Direct", "Off"};
      snprintf(buf, len, "%s", names[settings.meshAlerts]);
      break;
    }
    case MSG_SOUND:
      snprintf(buf, len, "%s", MSG_SOUND_NAMES[settings.msgSound]);
      break;
    case BIRTHDAY:
      if (!settings.bdayMonth) snprintf(buf, len, "Off");
      else snprintf(buf, len, "%u %s", settings.bdayDay, MONTH_NAMES[settings.bdayMonth - 1]);
      break;
    case BEACON_EVERY:
      snprintf(buf, len, "%u min", beaconIntervalMin(settings.beaconInterval));
      break;
    case BEACON_GPS: {
      static const char *const names[] = {"Always", "Move/6 h", "On move"};
      snprintf(buf, len, "%s", names[settings.beaconPos]);
      break;
    }
    default:
      buf[0] = 0;
  }
}

int cycle(int v, int dir, int count) { return (v + dir + count) % count; }

void change(int item, int dir) {
  switch (item) {
    case BRIGHT:
      settings.brightness = constrain(settings.brightness + dir, 0, BRIGHTNESS_COUNT - 1);
      powerApplyBrightness();
      break;
    case VOLUME:
      settings.volume = constrain(settings.volume + dir, 1, VOLUME_COUNT);
      beep(BUZZER_HZ, 60);  // a sample, even with key sounds off
      break;
    case SCREEN:
      settings.screenOff = cycle(settings.screenOff, dir, SCREEN_OFF_COUNT);
      break;
    case AUTO_OFF:
      settings.autoOff = cycle(settings.autoOff, dir, AUTO_OFF_COUNT);
      if (meshActive() && AUTO_OFF_MIN[settings.autoOff]) uiToast("Only with the mesh off");
      break;
    case SENS:
      settings.motionSens = cycle(settings.motionSens, dir, 3);
      break;
    case TZ:
      settings.tzMinutes = constrain(settings.tzMinutes + dir * 15, -12 * 60, 14 * 60);
      break;
    case GPS:
      settings.gpsMode = cycle(settings.gpsMode, dir, 3);
      gpsPower(settings.gpsMode != GPS_OFF);
      break;
    case ROTATE:  // turns this screen straight away
      settings.orientation = cycle(settings.orientation, dir, ORIENT_AUTO + 1);
      displayApplyOrientation();
      break;
    case REGION:  // applied when editing ends, not on every step
      settings.region = cycle(settings.region, dir, mt::REGION_COUNT);
      break;
    case PRESET:
      settings.preset = cycle(settings.preset, dir, mt::PRESET_COUNT);
      break;
    case SLOT: {  // 0 = Auto (from the channel name), then the band's slots
      int slots = settings.region ? mt::slotCount(mt::REGIONS[settings.region], mt::PRESETS[settings.preset]) : 0;
      settings.freqSlot = cycle(min((int)settings.freqSlot, slots), dir, slots + 1);
      break;
    }
    case HOPS:
      settings.hopLimit = constrain(settings.hopLimit + dir, 1, 7);
      break;
    case SHARE:
      settings.sharePos = cycle(settings.sharePos, dir, SHARE_EXACT + 1);
      break;
    case ALERTS:
      settings.meshAlerts = cycle(settings.meshAlerts, dir, ALERT_OFF + 1);
      break;
    case MSG_SOUND:  // with a sample of each
      settings.msgSound = cycle(settings.msgSound, dir, MSG_SOUND_COUNT);
      if (settings.msgSound == MSG_VIBRATE) vibrate(120);
      else soundMessage(settings.msgSound);
      break;
    case BIRTHDAY:
      setBirthdayIndex(cycle(birthdayIndex(), dir, 367));
      break;
    case BEACON_EVERY:  // 1..BEACON_COUNT-1 (index 0 is unused)
      settings.beaconInterval = 1 + cycle(settings.beaconInterval - 1, dir, BEACON_COUNT - 1);
      break;
    case BEACON_GPS:
      settings.beaconPos = cycle(settings.beaconPos, dir, BEACON_POS_MAX + 1);
      break;
  }
}

// After a setting that the radio or Bluetooth depends on was changed.
void applyRadio(int item) {
  if (item == MESH_ON || item == REGION || item == PRESET || item == SLOT) meshApplySettings();
  if (item == BLUETOOTH) bleApplySettings();
  if (item == WIFI) netApplySettings();
}

void drawRow(int item, int y, bool selected, bool editing) {
  char value[16];
  valueText(item, value, sizeof value);
  oled.setDrawColor(selected ? 0 : 1);
  oled.setFont(FONT_BODY);
  oled.drawStr(3, y + 9, LABELS[item]);
  if (item == BRIGHT || item == VOLUME) {
    int count = item == BRIGHT ? BRIGHTNESS_COUNT : VOLUME_COUNT;
    int level = item == BRIGHT ? settings.brightness : settings.volume - 1;
    for (int i = 0; i < count; i++) {
      int x = 92 + i * 6;
      if (i <= level) {
        oled.drawBox(x, y + 2, 4, 7);
      } else {
        oled.drawFrame(x, y + 2, 4, 7);
      }
    }
  } else if (editing) {
    int w = oled.getStrWidth(value);
    oled.drawStr(119 - w, y + 9, value);
    oled.drawStr(119 - w - 7, y + 9, "<");
    oled.drawStr(120, y + 9, ">");
  } else {
    uiRight(124, y + 9, value);
  }
  oled.setDrawColor(1);
}

// Portrait: the label in small text, the value under it on the right.
void drawRowTall(int item, int y, bool selected, bool editing) {
  int w = uiW();
  char value[16];
  valueText(item, value, sizeof value);
  oled.setDrawColor(selected ? 0 : 1);
  oled.setFont(FONT_SMALL);
  if ((int)oled.getStrWidth(LABELS[item]) > w - 4) oled.setFont(FONT_TINY);
  oled.drawStr(2, y + 8, LABELS[item]);
  oled.setFont(FONT_BODY);
  if (item == BRIGHT || item == VOLUME) {
    int count = item == BRIGHT ? BRIGHTNESS_COUNT : VOLUME_COUNT;
    int level = item == BRIGHT ? settings.brightness : settings.volume - 1;
    for (int i = 0; i < count; i++) {
      int x = w - 5 - (count - i) * 6;
      if (i <= level) {
        oled.drawBox(x, y + 11, 4, 7);
      } else {
        oled.drawFrame(x, y + 11, 4, 7);
      }
    }
  } else if (editing) {
    if ((int)oled.getStrWidth(value) > w - 20) oled.setFont(FONT_SMALL);
    uiCenter(y + 18, value);
    oled.setFont(FONT_BODY);
    oled.drawStr(2, y + 18, "<");
    oled.drawStr(w - 9, y + 18, ">");
  } else {
    if ((int)oled.getStrWidth(value) > w - 6) oled.setFont(FONT_SMALL);
    uiRight(w - 4, y + 18, value);
  }
  oled.setDrawColor(1);
}

// Rows the stationary build (env:station) doesn't offer: settingsApplyBuild()
// fixes them, or the hardware / apps they're for aren't there.
bool hiddenItem(int item) {
#if STATION
  switch (item) {
    case AUTO_OFF: case MOTION: case SENS: case GPS: case ROTATE: case LEVER: case CARE: case BATTERY:
    case POSITION: case BIRTHDAY: case BEACON_EVERY: case BEACON_GPS: case WIFI:
      return true;
  }
#endif
  (void)item;
  return false;
}

}  // namespace

void appSettings() {
  int vis[COUNT], n = 0;  // the rows shown, as Items
  for (int i = 0; i < COUNT; i++)
    if (!hiddenItem(i)) vis[n++] = i;
  int sel = 0, scroll = 0;  // sel indexes vis[]
  float barY = -1000;  // jumps to the first row
  bool editing = false;
  while (true) {
    int cur = vis[sel];
    switch (inputPoll()) {
      case Event::Back:
        if (editing) {
          editing = false;
          settingsSave();
          applyRadio(cur);
          break;
        }
        return;
      case Event::Down:
        if (editing) {
          change(cur, 1);
        } else {
          sel = (sel + 1) % n;
        }
        if (!(editing && cur == VOLUME)) uiClick();  // the volume sample is the click
        break;
      case Event::Up:
        if (editing) {
          change(cur, -1);
        } else {
          sel = (sel + n - 1) % n;
        }
        if (!(editing && cur == VOLUME)) uiClick();  // the volume sample is the click
        break;
      case Event::Select:
        if (bool *f = flag(cur)) {
          *f = !*f;
          if (cur == FLIP) displayApplyFlip();
          if (cur == FLIP || cur == LEVER) displayApplyOrientation();
          if (cur == POSITION) {
            if (settings.fixedPos && !settings.fixedLat && !settings.fixedLon) uiToast("Set on web page or app");
            meshPositionChanged();
          }
          settingsSave();
          applyRadio(cur);
        } else if (cur == RESET) {
          if (uiConfirm("Settings", "Reset everything?")) {
            settingsReset();
            displayApplyFlip();
            displayApplyOrientation();
            powerApplyBrightness();
            gpsPower(settings.gpsMode != GPS_OFF);
            meshApplySettings();
            bleApplySettings();
            netApplySettings();
            uiToast("Defaults restored");
          }
        } else {
          editing = !editing;
          if (!editing) {
            settingsSave();
            applyRadio(cur);
          }
        }
        uiSelect();
        break;
      default:
        break;
    }

    // Sizes for the current orientation (it can change while this is open)
    bool tall = uiPortrait();
    int w = uiW(), top = uiTop();
    int rowH = tall ? ROW_H_TALL : ROW_H;
    int rows = tall ? (uiH() - top) / rowH : ROWS;
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + rows) scroll = sel - rows + 1;
    float want = top + (sel - scroll) * rowH;
    barY += (want - barY) * 0.5f;
    if (fabsf(want - barY) < 0.5f || fabsf(want - barY) > uiH()) barY = want;

    oled.clearBuffer();
    uiHeader("Settings");
    oled.drawRBox(0, (int)barY, w - 2, rowH - 1, 2);
    for (int row = 0; row < rows && scroll + row < n; row++) {
      int item = vis[scroll + row];
      int y = top + row * rowH;
      // Rows the moving bar covers draw inverted
      bool covered = fabsf(barY - y) < rowH / 2;
      if (tall) drawRowTall(item, y, covered, editing && item == vis[sel]);
      else drawRow(item, y, covered, editing && item == vis[sel]);
    }
    // Scrollbar
    int trackH = rows * rowH;
    int barH = trackH * min(rows, n) / n;
    oled.drawVLine(w - 1, top, trackH);
    oled.drawBox(w - 2, n > rows ? top + (trackH - barH) * scroll / (n - rows) : top, 2, barH);
    uiSend();
    delay(15);
  }
}
