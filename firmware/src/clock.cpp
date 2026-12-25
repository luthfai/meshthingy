#include <Arduino.h>
#include <sys/time.h>
#include "clock.h"
#include "sensors.h"
#include "settings.h"

static const uint32_t SYNC_PERIOD_MS = 60000;

static bool valid = false;
static bool fromMesh = false;
static uint32_t syncedAt = 0;
static const uint32_t MESH_RESYNC_MS = 12 * 3600 * 1000UL;

void clockService() {
  if (valid && millis() - syncedAt < SYNC_PERIOD_MS) return;
  struct tm utc;
  if (!gpsUtc(utc)) return;
  // The default TZ is UTC, so mktime() is timegm() here.
  struct timeval tv = {mktime(&utc), 0};
  settimeofday(&tv, nullptr);
  if (!valid) Serial.printf("Clock:   set from GPS, %04d-%02d-%02d %02d:%02d:%02d UTC\n",
                            utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                            utc.tm_hour, utc.tm_min, utc.tm_sec);
  valid = true;
  fromMesh = false;
  syncedAt = millis();
}

bool clockValid() { return valid; }

void clockResume() {
  valid = true;
  fromMesh = false;
}

void clockSetFromNet() {
  if (!valid || fromMesh) Serial.println("Clock:   set from the internet");
  valid = true;
  fromMesh = false;
}

void clockSetFromMesh(uint32_t unixTime) {
  if (valid && (!fromMesh || millis() - syncedAt < MESH_RESYNC_MS)) return;
  struct timeval tv = {(time_t)unixTime, 0};
  settimeofday(&tv, nullptr);
  if (!valid) {
    struct tm utc;
    time_t t = unixTime;
    gmtime_r(&t, &utc);
    Serial.printf("Clock:   set from the mesh, %04d-%02d-%02d %02d:%02d:%02d UTC\n", utc.tm_year + 1900,
                  utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
  }
  valid = true;
  fromMesh = true;
  syncedAt = millis();
}

bool clockFromMesh() { return valid && fromMesh; }

bool clockLocal(struct tm &tm) {
  if (!valid) return false;
  time_t t = time(nullptr) + settings.tzMinutes * 60;
  gmtime_r(&t, &tm);
  return true;
}

void clockFormat(char *buf, size_t len, const struct tm &tm, bool seconds) {
  int hour = tm.tm_hour;
  if (!settings.clock24h) {
    hour %= 12;
    if (hour == 0) hour = 12;
  }
  if (seconds) {
    snprintf(buf, len, "%d:%02d:%02d", hour, tm.tm_min, tm.tm_sec);
  } else {
    snprintf(buf, len, settings.clock24h ? "%02d:%02d" : "%d:%02d", hour, tm.tm_min);
  }
}
