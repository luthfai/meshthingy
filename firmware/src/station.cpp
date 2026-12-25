// The stationary build (env:station, -DSTATION=1) leaves out the GPS, timer /
// stopwatch and birthday apps; these stand in for the parts of them that the
// rest of the firmware calls from powerService() and the header.
#if STATION
#include <stdint.h>
#include "apps.h"

void gpsService() {}
void birthdayService() {}
bool birthdayToday() { return false; }
bool timerAlarmDue() { return false; }
uint32_t timerMsLeft() { return 0; }
void timerRing() {}
bool stopwatchRunning() { return false; }
#endif
