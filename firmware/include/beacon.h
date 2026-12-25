#pragma once

#include <stdint.h>

// Deep-sleep beacon mode (src/beacon.cpp). The board deep-sleeps for the whole
// beacon interval. Each timer wake is a cold boot that runs a short screenless
// beacon window: listen, get a GPS fix if the policy wants one, then send
// position + telemetry (and node info every 3 h), and sleep again. The lever
// push (IO10) or a USB plug-in (IO17) wakes the chip at once, via ext1, and
// exits to the normal UI. Both are RTC GPIOs on the S3 (GPIO0-21).
//
// The state lives in RTC memory: it survives deep sleep and nothing else, so
// any real power loss or other reset disarms beacon mode.
//
// The pure decision logic (src/beacon_logic.cpp) is host-tested by
// tools/hostsim/build.sh beacon. The hardware side is src/beacon.cpp.

// Interval table in minutes, Settings > Beacon every. Index 0 is unused (it
// meant "off" in an unflashed draft; settingsLoad() maps it to the default).
constexpr uint8_t BEACON_MIN[] = {0, 5, 10, 15, 30, 60};
constexpr int BEACON_COUNT = 6;
constexpr uint8_t BEACON_DEFAULT = 3;  // 15 min

constexpr int BEACON_EMPTY_MV = 3300;              // the gauge's empty cell, at two reads
constexpr uint32_t BEACON_FIX_MAX_AGE_MIN = 6 * 60;    // MOTION_6H: refresh a fix this old
constexpr uint32_t BEACON_NODEINFO_EVERY_MIN = 3 * 60;  // as the normal mesh does

enum BeaconPos : uint8_t {
  BEACON_POS_ALWAYS = 0,       // fresh GPS fix every beacon
  BEACON_POS_MOTION_6H = 1,    // on motion, or when the last fix is > 6 h old
  BEACON_POS_MOTION_ONLY = 2,  // on motion only
};
constexpr uint8_t BEACON_POS_MAX = BEACON_POS_MOTION_ONLY;

struct BeaconState {
  uint32_t magic;          // BEACON_MAGIC while armed
  uint32_t count;          // beacon windows run since entry
  uint32_t minutes;        // minutes since entry (interval steps)
  bool clockOk;            // the wall clock was set: time() survives deep sleep
  bool hasFix;             // lat / lng / alt hold the last fix
  uint32_t fixMinutes;     // `minutes` when it was taken
  double lat, lng;
  float alt;
  bool nodeInfoSent;
  uint32_t nodeInfoMinutes;
  bool hasPose;            // the board's pose at the last beacon, for motion
  float ax, ay, az;        // g
};
constexpr uint32_t BEACON_MAGIC = 0xBEAC0002;

enum class BeaconWake : uint8_t { Timer, Ext1, Other };
enum class BeaconBoot : uint8_t {
  Normal,  // not armed (or stale): the normal boot, nothing to say
  Exit,    // lever / USB woke us: leave beacon mode, normal boot
  Beacon,  // timer: run the beacon window and sleep again
};

// --- pure logic (src/beacon_logic.cpp) ---

uint8_t beaconIntervalMin(uint8_t idx);  // 0 when off or out of range
BeaconState beaconArm(bool clockOk);
bool beaconValid(const BeaconState &st);
// deepSleepWake: esp_reset_reason() == ESP_RST_DEEPSLEEP.
BeaconBoot beaconBootAction(const BeaconState &st, bool deepSleepWake, BeaconWake cause);
// Moved since the last beacon: any axis changed by more than thresholdG.
// False without a stored pose (the first beacon has no fix anyway).
bool beaconMoved(const BeaconState &st, float x, float y, float z, float thresholdG);
// Should this window try for a fresh GPS fix? sharing = Settings > Share GPS
// is not Off (without it no position goes out, so no fix is needed).
bool beaconWantsFix(const BeaconState &st, uint8_t posPolicy, bool moved, bool sharing);
bool beaconNodeInfoDue(const BeaconState &st);
bool beaconBatteryEmpty(int mv);
// After a window: remember the fix / pose / node info and step the clock.
void beaconRecordFix(BeaconState &st, double lat, double lng, float alt);
void beaconWindowDone(BeaconState &st, uint8_t intervalMin, bool nodeInfoSent);

// --- hardware side (src/beacon.cpp) ---

bool beaconArmed();
// From the UI (Mesh > Beacon mode, after the confirm): checks the radio and
// battery, shows why not with a toast, otherwise saves, blanks the screen and
// deep-sleeps; the first beacon runs a second later. Returns only on refusal.
void beaconStart();
// Right after settingsLoad(). A timer wake runs the beacon window and goes
// back to sleep (no return). Returns true on a lever / USB exit (sent = beacons
// sent this session), false for a normal boot.
bool beaconBoot(uint32_t &sent);
