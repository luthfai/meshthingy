#include <Arduino.h>
#include <Preferences.h>
#include "meshproto.h"
#include "settings.h"

const uint8_t BRIGHTNESS[] = {1, 24, 80, 160, 255};
const uint16_t SCREEN_OFF_S[] = {15, 30, 60, 120, 300, 0};
const uint16_t AUTO_OFF_MIN[] = {5, 15, 30, 60, 240, 0};
const uint8_t MOTION_THRESHOLD[] = {20, 10, 5};  // ~0.31 g, 0.16 g, 0.08 g
// The transducer's push per cycle grows with the duty up to 50 % (full volume);
// these are roughly 7 dB apart. Tune by ear.
const uint16_t VOLUME_DUTY[] = {16, 40, 92, 205, 512};

static const Settings DEFAULTS = {
    3,          // brightness
    1,          // screen off after 30 s
    2,          // power off after 30 min asleep
    true,       // wake on motion
    1,          // medium sensitivity
    true,       // key sounds
    true,       // haptics
    0,          // UTC
    true,       // 24 h
    GPS_AWAKE,  // GPS
    false,      // flip
    false,      // charge limit
    0,          // digital clock
    3,          // volume, middle of 1..5
    true,       // mesh radio on (once a region is chosen)
    0,          // region not chosen
    0,          // LongFast
    SHARE_OFF,  // position not shared
    ALERT_ALL,  // alert for every message
    false,      // Bluetooth off
    0,          // frequency slot from the channel name, as stock firmware
    3,          // hop limit, Meshtastic's default
    0,          // owner.h defaults not applied yet
    BEACON_DEFAULT,        // beacon every 15 min (only while beacon mode is on)
    BEACON_POS_MOTION_6H,  // beacon: fresh GPS fix on motion or > 6 h old
    ORIENT_LANDSCAPE,      // screen not rotated
    false,                 // lever not reversed in portrait
    0,                     // message sound: Classic (MSG_CLASSIC)
    0, 1,                  // no birthday set
    false,                 // a battery is fitted
    false, 0, 0, 0,        // position from the GPS; no fixed one
    false,                 // WiFi only while the WiFi app is open
    ROLE_CLIENT,           // repeats like any other node
};

Settings settings = DEFAULTS;

// Stored as one blob. Fields are only ever appended, so a shorter blob from
// older firmware loads over the defaults as a prefix.
void settingsLoad() {
  Preferences prefs;
  prefs.begin("settings", true);
  size_t len = prefs.getBytesLength("v1");
  settings = DEFAULTS;
  if (len > 0 && len <= sizeof settings) prefs.getBytes("v1", &settings, len);
  prefs.end();
  if (settings.brightness >= BRIGHTNESS_COUNT) settings.brightness = DEFAULTS.brightness;
  if (settings.screenOff >= SCREEN_OFF_COUNT) settings.screenOff = DEFAULTS.screenOff;
  if (settings.autoOff >= AUTO_OFF_COUNT) settings.autoOff = DEFAULTS.autoOff;
  if (settings.motionSens > 2) settings.motionSens = DEFAULTS.motionSens;
  if (settings.gpsMode > GPS_OFF) settings.gpsMode = DEFAULTS.gpsMode;
  if (settings.volume < 1 || settings.volume > VOLUME_COUNT) settings.volume = DEFAULTS.volume;
  if (settings.region >= mt::REGION_COUNT) settings.region = DEFAULTS.region;
  if (settings.preset >= mt::PRESET_COUNT) settings.preset = DEFAULTS.preset;
  if (settings.sharePos > SHARE_EXACT) settings.sharePos = DEFAULTS.sharePos;
  if (settings.meshAlerts > ALERT_OFF) settings.meshAlerts = DEFAULTS.meshAlerts;
  if (settings.meshRole > ROLE_ROUTER) settings.meshRole = DEFAULTS.meshRole;
  if (settings.hopLimit < 1 || settings.hopLimit > 7) settings.hopLimit = DEFAULTS.hopLimit;
  if (settings.beaconInterval == 0 || settings.beaconInterval >= BEACON_COUNT) settings.beaconInterval = DEFAULTS.beaconInterval;
  if (settings.beaconPos > BEACON_POS_MAX) settings.beaconPos = DEFAULTS.beaconPos;
  if (settings.orientation > ORIENT_AUTO) settings.orientation = DEFAULTS.orientation;
  if (settings.msgSound >= 6) settings.msgSound = DEFAULTS.msgSound;  // MSG_SOUND_COUNT
  if (settings.bdayMonth > 12 || settings.bdayDay < 1 || settings.bdayDay > 31) {
    settings.bdayMonth = DEFAULTS.bdayMonth;
    settings.bdayDay = DEFAULTS.bdayDay;
  }
  if (abs(settings.fixedLat) > 900000000 || abs(settings.fixedLon) > 1800000000) {
    settings.fixedLat = settings.fixedLon = settings.fixedAlt = 0;
  }
  settingsApplyBuild();
}

void settingsApplyBuild() {
#if STATION
  settings.noBattery = true;
  settings.wifiAlways = true;
  settings.gpsMode = GPS_OFF;
  settings.fixedPos = true;
  settings.wakeOnMotion = false;
  settings.orientation = ORIENT_LANDSCAPE;
  settings.leverSwap = false;
  settings.chargeLimit = false;
  settings.autoOff = AUTO_OFF_COUNT - 1;  // never
  settings.bdayMonth = 0;                 // no birthday greeting
#else
  settings.meshRole = ROLE_CLIENT;  // a router belongs in a fixed place
#endif
}

void settingsSave() {
  settingsApplyBuild();
  Preferences prefs;
  prefs.begin("settings", false);
  prefs.putBytes("v1", &settings, sizeof settings);
  prefs.end();
}

void settingsReset() {
  settings = DEFAULTS;  // ownerVersion 0: meshApplySettings() brings back owner.h's defaults
  settingsSave();       // (and the stationary build's fixed values)
}
