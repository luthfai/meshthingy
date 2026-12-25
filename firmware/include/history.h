#pragma once

#include <stdint.h>

// 24 hours of weather and battery readings, one every 2 minutes. Samples keep
// coming while the board light-sleeps (the power manager wakes it for each one).
//
// It survives a power-off or restart: historySave() writes it to flash
// (/history.bin, at power-off, before restarts and every 30 min) with the time
// of the last sample. At boot the saved samples wait until the clock is set
// (GPS, WiFi or the phone app), then go back in front of the new ones with a
// gap for the time the board was off; if that was over 24 h, they're dropped.
// Nothing is saved while the clock is unknown, so samples never land at the
// wrong time.

struct Sample {
  int16_t tempC10;       // 0.1 C
  uint16_t humidity10;   // 0.1 %
  uint16_t pressure10;   // 0.1 hPa
  uint16_t batteryMv;    // cell estimate
  uint8_t flags;         // SAMPLE_*
};
enum : uint8_t {
  SAMPLE_USB = 1,  // on USB power (not counted for the drain)
  SAMPLE_GAP = 2,  // no reading: the board was off
  SAMPLE_BT = 4,   // Bluetooth was on (the drain is measured per state)
};

static const int HISTORY_LEN = 720;
static const uint32_t HISTORY_PERIOD_MS = 2 * 60 * 1000;

void historyBegin();                // after meshBegin() (it mounts LittleFS): loads the saved log
void historySave();                 // now (power off, restart); needs the clock
void historyService();              // takes a sample when one is due
uint32_t historyDueInMs();          // for the sleep timer
int historyCount();
const Sample &historyAt(int i);     // 0 = oldest
bool historyHasWeather();           // the BME280 was there for the samples
bool historyWaitingForClock();      // saved samples are waiting for the time to place them
float pressureTrend3h();            // hPa change over the last 3 h, NAN until there is 3 h of data

// The last spanMs of one field, averaged into n columns, newest on the right;
// NAN where there is no data (not yet, or the board was off).
void historySeries(float *out, int n, uint32_t spanMs, float (*field)(const Sample &));

// Power use from the latest stretch on battery with Bluetooth in one state (no
// USB, no gap, up to 24 h): a straight-line fit of the charge from the cell
// voltage. After a charge the first 90 min are skipped: the cell's voltage
// keeps settling for a while with no load, which would read as a big drain.
// False until 30 min are left to fit.
struct Drain {
  float hours;       // length of the fitted stretch
  float pctPerHour;  // % of the battery per hour
  float mA;          // the same in mA, from BATT_CAPACITY_MAH
  float mAErr;       // the fit's standard error, in mA: small = trustworthy
  bool bluetooth;    // measured with Bluetooth on
};
static const uint32_t DRAIN_SETTLE_MIN = 90;  // skipped after unplugging USB
bool historyDrain(Drain &out);
