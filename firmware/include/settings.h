#pragma once

#include <stdint.h>

#include "beacon.h"  // the beacon value tables (validation)

// 1 in the stationary build (platformio.ini env:station)
#ifndef STATION
#define STATION 0
#endif

// User settings, kept in NVS. Changed from the Settings app.

enum GpsMode : uint8_t { GPS_AWAKE, GPS_ALWAYS, GPS_OFF };
// Landscape 128 x 64; portrait 64 x 128 with the board held 90 degrees
// clockwise (lever on the right); auto follows the accelerometer.
enum Orientation : uint8_t { ORIENT_LANDSCAPE, ORIENT_PORTRAIT, ORIENT_AUTO };

struct Settings {
  uint8_t brightness;   // index into BRIGHTNESS
  uint8_t screenOff;    // index into SCREEN_OFF_S
  uint8_t autoOff;      // index into AUTO_OFF_MIN
  bool wakeOnMotion;
  uint8_t motionSens;   // 0 low, 1 medium, 2 high
  bool sound;           // key clicks
  bool haptics;         // vibration on select and alerts
  int16_t tzMinutes;    // local time offset from UTC
  bool clock24h;
  uint8_t gpsMode;      // GpsMode
  bool flip;            // screen rotated 180 degrees
  bool chargeLimit;     // battery care: stop charging around 80 %
  uint8_t clockFace;    // 0 digital, 1 analog
  // 1..VOLUME_COUNT. Fits in what was padding, so older blobs still load, with 0
  // here: settingsLoad() turns that into the default.
  uint8_t volume;
  // Only append below this line: a shorter blob saved by older firmware loads
  // as a prefix, and the fields it doesn't have keep their defaults.
  bool meshOn;          // LoRa mesh radio
  uint8_t region;       // index into mt::REGIONS; 0 = not chosen yet, radio stays off
  uint8_t preset;       // index into mt::PRESETS; 0 = LongFast
  uint8_t sharePos;     // SharePos
  uint8_t meshAlerts;   // MeshAlerts
  bool bluetooth;
  uint8_t freqSlot;     // LoRa frequency slot 1..mt::slotCount(); 0 = from the channel name
  uint8_t hopLimit;     // hops our own packets may take, 1..7
  uint8_t ownerVersion; // owner.h defaults applied up to this OWNER_VERSION
  uint8_t beaconInterval;  // index into BEACON_MIN, 1..BEACON_COUNT-1
  uint8_t beaconPos;       // BeaconPos
  uint8_t orientation;     // Orientation (Settings > Rotation)
  bool leverSwap;          // portrait only: lever up / down reversed
  uint8_t msgSound;        // MsgSound (sound.h): the mesh message alert
  uint8_t bdayMonth;       // birthday 1..12, 0 = off
  uint8_t bdayDay;         // 1..31
  // A board run from USB alone (a stationary node): no gauge, no empty-cell
  // cut-off, no charging screen; telemetry says "powered".
  bool noBattery;
  // Position: true = the fixed one below instead of the GPS (set on the web
  // page or from the phone app). 0, 0 = not set yet, nothing is sent.
  bool fixedPos;
  int32_t fixedLat, fixedLon;  // degrees x 1e7
  int32_t fixedAlt;            // m above sea level
  // WiFi on the home network all the time (a stationary node): the web page,
  // firmware updates and NTP stay available. Off = only while the WiFi app is open.
  bool wifiAlways;
  uint8_t meshRole;     // MeshRole; only the station build offers it, the handheld is a client
};

// Approx is Meshtastic's default for the public channel (precision 13, ~3 km).
enum SharePos : uint8_t { SHARE_OFF, SHARE_APPROX, SHARE_EXACT };
// How it repeats other nodes' packets, as stock's roles: a client leaves out
// what a neighbour repeated first; router late repeats everything, after the
// others; router repeats everything, before the others.
enum MeshRole : uint8_t { ROLE_CLIENT, ROLE_ROUTER_LATE, ROLE_ROUTER };
enum MeshAlerts : uint8_t { ALERT_ALL, ALERT_DIRECT, ALERT_OFF };

extern Settings settings;

extern const uint8_t BRIGHTNESS[];     // SSD1306 contrast per level
extern const uint16_t SCREEN_OFF_S[];  // 0 = never
extern const uint16_t AUTO_OFF_MIN[];  // minutes asleep before switching off, 0 = never
extern const uint8_t MOTION_THRESHOLD[];  // LIS3DSH state machine units (~16 mg)
extern const uint16_t VOLUME_DUTY[];   // buzzer PWM duty per volume level, out of 1024
static const int BRIGHTNESS_COUNT = 5;
static const int VOLUME_COUNT = 5;
static const int SCREEN_OFF_COUNT = 6;
static const int AUTO_OFF_COUNT = 6;

void settingsLoad();
void settingsSave();
// The stationary build (env:station) fixes what a node on USB power needs, over
// whatever NVS holds: no battery, WiFi always on, GPS off, the fixed position,
// no motion wake, landscape, no auto-off, no birthday. Run by settingsLoad()
// and settingsSave(); nothing elsewhere. Does nothing in the normal build.
void settingsApplyBuild();
void settingsReset();
