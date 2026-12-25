// Deep-sleep beacon mode: the pure decisions in src/beacon_logic.cpp (boot
// action per wake cause, GPS fix policy, motion, node info cadence, battery),
// plus a replay of a day of 15-minute beacons.
#include <stdio.h>

#include "beacon.h"

static int pass = 0, fail = 0;
#define CHECK(cond)                                              \
  do {                                                           \
    if (cond) pass++;                                            \
    else { fail++; printf("FAIL %d: %s\n", __LINE__, #cond); }  \
  } while (0)

int main() {
  // Interval table
  CHECK(beaconIntervalMin(0) == 0);
  CHECK(beaconIntervalMin(BEACON_DEFAULT) == 15);
  CHECK(beaconIntervalMin(BEACON_COUNT - 1) == 60);
  CHECK(beaconIntervalMin(BEACON_COUNT) == 0);
  CHECK(beaconIntervalMin(255) == 0);

  // Boot action
  BeaconState off = {};
  BeaconState on = beaconArm(false);
  CHECK(beaconValid(on) && !beaconValid(off));
  CHECK(on.count == 0 && on.minutes == 0 && !on.hasFix && !on.hasPose && !on.nodeInfoSent);
  CHECK(beaconArm(true).clockOk);
  CHECK(beaconBootAction(off, true, BeaconWake::Timer) == BeaconBoot::Normal);
  CHECK(beaconBootAction(off, true, BeaconWake::Ext1) == BeaconBoot::Normal);
  CHECK(beaconBootAction(off, false, BeaconWake::Other) == BeaconBoot::Normal);
  CHECK(beaconBootAction(on, true, BeaconWake::Timer) == BeaconBoot::Beacon);
  CHECK(beaconBootAction(on, true, BeaconWake::Ext1) == BeaconBoot::Exit);
  CHECK(beaconBootAction(on, true, BeaconWake::Other) == BeaconBoot::Normal);
  // Armed but not a deep-sleep wake (panic / watchdog keep RTC memory): stale
  CHECK(beaconBootAction(on, false, BeaconWake::Timer) == BeaconBoot::Normal);
  CHECK(beaconBootAction(on, false, BeaconWake::Ext1) == BeaconBoot::Normal);
  BeaconState junk = on;
  junk.magic ^= 1;
  CHECK(beaconBootAction(junk, true, BeaconWake::Timer) == BeaconBoot::Normal);

  // Battery
  CHECK(beaconBatteryEmpty(3299));
  CHECK(!beaconBatteryEmpty(3300));
  CHECK(!beaconBatteryEmpty(4100));

  // Motion: no pose stored -> not moved
  CHECK(!beaconMoved(on, 0, 0, 1, 0.16f));
  BeaconState posed = on;
  posed.hasPose = true;
  posed.ax = 0;
  posed.ay = 0;
  posed.az = 1;
  CHECK(!beaconMoved(posed, 0.05f, -0.05f, 0.98f, 0.16f));
  CHECK(beaconMoved(posed, 0.2f, 0, 1, 0.16f));
  CHECK(beaconMoved(posed, 0, -0.2f, 1, 0.16f));
  CHECK(beaconMoved(posed, 0, 0, 0.8f, 0.16f));
  CHECK(!beaconMoved(posed, 0, 0, 0.8f, 0.31f));  // low sensitivity

  // Fix policy
  for (uint8_t p = 0; p <= BEACON_POS_MAX; p++) {
    CHECK(!beaconWantsFix(on, p, true, false));  // not sharing: never
    CHECK(beaconWantsFix(on, p, false, true));   // no fix yet: always
  }
  BeaconState fixed = on;
  beaconRecordFix(fixed, 25.03, 121.56, 30);
  CHECK(fixed.hasFix && fixed.fixMinutes == 0 && fixed.lat == 25.03 && fixed.lng == 121.56);
  CHECK(beaconWantsFix(fixed, BEACON_POS_ALWAYS, false, true));
  CHECK(!beaconWantsFix(fixed, BEACON_POS_MOTION_6H, false, true));
  CHECK(!beaconWantsFix(fixed, BEACON_POS_MOTION_ONLY, false, true));
  CHECK(beaconWantsFix(fixed, BEACON_POS_MOTION_6H, true, true));
  CHECK(beaconWantsFix(fixed, BEACON_POS_MOTION_ONLY, true, true));
  fixed.minutes = BEACON_FIX_MAX_AGE_MIN - 1;
  CHECK(!beaconWantsFix(fixed, BEACON_POS_MOTION_6H, false, true));
  fixed.minutes = BEACON_FIX_MAX_AGE_MIN;
  CHECK(beaconWantsFix(fixed, BEACON_POS_MOTION_6H, false, true));
  CHECK(!beaconWantsFix(fixed, BEACON_POS_MOTION_ONLY, false, true));
  // uint32 wrap of the minute counter (~8000 years, but the maths must hold)
  fixed.fixMinutes = 0xFFFFFF00u;
  fixed.minutes = 0xFFFFFF00u + 10;
  CHECK(!beaconWantsFix(fixed, BEACON_POS_MOTION_6H, false, true));

  // Node info: first window, then every 3 h
  BeaconState ni = on;
  CHECK(beaconNodeInfoDue(ni));
  beaconWindowDone(ni, 15, true);
  CHECK(ni.nodeInfoSent && ni.nodeInfoMinutes == 0 && ni.minutes == 15 && ni.count == 1);
  CHECK(!beaconNodeInfoDue(ni));
  beaconWindowDone(ni, 15, false);
  CHECK(ni.nodeInfoMinutes == 0 && ni.minutes == 30 && ni.count == 2);

  // A day of 15-minute beacons, stationary, MOTION_6H: node info 8 times
  // (every 3 h), a fix on the first window and then every 6 h.
  BeaconState st = beaconArm(true);
  int nodeInfos = 0, fixes = 0, lastFixAt = -1;
  bool fixGap = true;
  for (int w = 0; w < 96; w++) {
    CHECK(beaconBootAction(st, true, BeaconWake::Timer) == BeaconBoot::Beacon);
    bool moved = beaconMoved(st, 0, 0, 1, 0.16f);
    CHECK(!moved);
    if (beaconWantsFix(st, BEACON_POS_MOTION_6H, moved, true)) {
      if (lastFixAt >= 0 && (int)st.minutes - lastFixAt != 360) fixGap = false;
      lastFixAt = st.minutes;
      beaconRecordFix(st, 25.0, 121.5, 10);
      fixes++;
    }
    st.hasPose = true;
    st.ax = st.ay = 0;
    st.az = 1;
    bool n = beaconNodeInfoDue(st);
    if (n) nodeInfos++;
    beaconWindowDone(st, 15, n);
  }
  CHECK(st.count == 96 && st.minutes == 24 * 60);
  CHECK(nodeInfos == 8);
  CHECK(fixes == 4);
  CHECK(fixGap);
  // Moving it then asks for a fix at the next window
  CHECK(beaconWantsFix(st, BEACON_POS_MOTION_6H, beaconMoved(st, 0.5f, 0, 0.9f, 0.16f), true));
  // And the lever still exits
  CHECK(beaconBootAction(st, true, BeaconWake::Ext1) == BeaconBoot::Exit);

  printf("%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
