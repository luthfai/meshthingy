#pragma once

#include <time.h>

// Wall clock. Set from the GPS whenever it has the date and time, or over WiFi; the RTC keeps
// it running through light sleep (but not through a power-off).

void clockService();             // call regularly: syncs from the GPS
bool clockValid();               // false until the GPS has given us the time once
void clockSetFromNet();          // the system time was just set over the internet (NTP)
void clockResume();
// A time heard on the mesh (another node's GPS position). Taken only while the
// clock isn't set from the GPS, NTP or the phone app, as stock firmware does;
// those replace it. A board without a GPS gets its clock this way.
void clockSetFromMesh(uint32_t unixTime);
bool clockFromMesh();            // the clock came from the mesh (a weaker source)              // after a deep-sleep wake: time() kept running in the RTC
bool clockLocal(struct tm &tm);  // local time (UTC + the Settings offset)
void clockFormat(char *buf, size_t len, const struct tm &tm, bool seconds);  // 12 / 24 h per settings
