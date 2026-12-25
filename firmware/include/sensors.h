#pragma once

#include <stdint.h>
#include <time.h>

// I2C sensors (BME280, LIS3DSH) and the GNSS module.

struct Readings {
  bool bmeOk;
  float tempC, humidity, pressureHpa;

  bool accelOk;
  float ax, ay, az;  // g
  bool accelInt;

  bool gpsOn;
  uint32_t gpsChars, gpsSentences, gpsBad, gpsPps, gpsSats;
  bool gpsFix;
  double lat, lng;
  float altM;
  float speedKmh, courseDeg, hdop;
  bool speedOk, courseOk;
  uint32_t fixAgeMs;
  bool gpsTimeOk;
  uint8_t hour, minute, second;
};

void sensorsBegin();
void sensorsUpdate();              // call often, feeds the GPS parser (inputPoll() does)
const Readings &sensorsRead();     // sample everything, returns the latest values
void sensorsReport();              // print the latest values
bool accelReadG(float &x, float &y, float &z);  // raw LIS3DSH axes, in g
void accelPowerDown();             // before deep sleep
void sensorsFastWeather(bool on);  // BME280 every 200 ms instead of 1 s (the birthday candles' blow sensor)
void i2cScan();
void gpsToggleRaw();               // echo raw NMEA to serial on/off

void gpsPower(bool on);            // ATGM336H ON/OFF; the backup cell keeps it warm
bool gpsPowered();
bool gpsHasFix();                  // cheap check, no I2C
bool gpsUtc(struct tm &utc);       // fresh UTC date and time from the GPS

// Wake-on-motion: the LIS3DSH's state machine 2 raises INT1 when any axis moves
// `threshold` (~16 mg units) away from the pose it is in when armed.
bool accelWakeArm(uint8_t threshold);  // false if the interrupt won't stay quiet
void accelWakeDisarm();
bool accelIntActive();
