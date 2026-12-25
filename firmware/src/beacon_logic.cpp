// Deep-sleep beacon mode: the pure decisions (no hardware), host-tested by
// tools/hostsim/build.sh beacon. See beacon.h.

#include <math.h>

#include "beacon.h"

uint8_t beaconIntervalMin(uint8_t idx) { return idx < BEACON_COUNT ? BEACON_MIN[idx] : 0; }

BeaconState beaconArm(bool clockOk) {
  BeaconState st = {};
  st.magic = BEACON_MAGIC;
  st.clockOk = clockOk;
  return st;
}

bool beaconValid(const BeaconState &st) { return st.magic == BEACON_MAGIC; }

BeaconBoot beaconBootAction(const BeaconState &st, bool deepSleepWake, BeaconWake cause) {
  if (!beaconValid(st)) return BeaconBoot::Normal;
  // Armed, but not woken from our deep sleep (a panic or watchdog reset keeps
  // RTC memory): stale, drop it.
  if (!deepSleepWake) return BeaconBoot::Normal;
  if (cause == BeaconWake::Timer) return BeaconBoot::Beacon;
  if (cause == BeaconWake::Ext1) return BeaconBoot::Exit;
  return BeaconBoot::Normal;
}

bool beaconMoved(const BeaconState &st, float x, float y, float z, float thresholdG) {
  if (!st.hasPose) return false;
  return fabsf(x - st.ax) > thresholdG || fabsf(y - st.ay) > thresholdG || fabsf(z - st.az) > thresholdG;
}

bool beaconWantsFix(const BeaconState &st, uint8_t posPolicy, bool moved, bool sharing) {
  if (!sharing) return false;
  if (posPolicy == BEACON_POS_ALWAYS || !st.hasFix || moved) return true;
  return posPolicy == BEACON_POS_MOTION_6H && st.minutes - st.fixMinutes >= BEACON_FIX_MAX_AGE_MIN;
}

bool beaconNodeInfoDue(const BeaconState &st) {
  return !st.nodeInfoSent || st.minutes - st.nodeInfoMinutes >= BEACON_NODEINFO_EVERY_MIN;
}

bool beaconBatteryEmpty(int mv) { return mv < BEACON_EMPTY_MV; }

void beaconRecordFix(BeaconState &st, double lat, double lng, float alt) {
  st.hasFix = true;
  st.fixMinutes = st.minutes;
  st.lat = lat;
  st.lng = lng;
  st.alt = alt;
}

void beaconWindowDone(BeaconState &st, uint8_t intervalMin, bool nodeInfoSent) {
  if (nodeInfoSent) {
    st.nodeInfoSent = true;
    st.nodeInfoMinutes = st.minutes;
  }
  st.count++;
  st.minutes += intervalMin;
}
