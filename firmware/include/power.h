#pragma once

#include <stdint.h>

// Battery gauge and power saving.
//
// Idle: the screen dims, then switches off. On battery the chip then light-sleeps
// (~0.5 mA for the board) until the lever, motion (LIS3DSH INT1) or USB wakes it,
// and after Settings > Auto off it cuts its own power. On USB it only
// blanks the screen. A motion wake only lights the screen for a glance: unless
// the lever is touched, it goes back to sleep after a few seconds.

enum class ChargeState {
  Battery,   // running from the cell
  Charging,
  Full,
  Held,      // battery care: charging paused around 80 %
  External,  // no battery fitted (Settings > Battery: None): USB powers the board
};

struct BatteryInfo {
  float vsys;    // V, charger output
  float cell;    // V, estimated cell voltage (on USB: VSYS - 225 mV); VSYS with no battery
  int percent;   // estimated from the cell voltage
  bool usb;
  ChargeState state;
};

enum class WakeReason { None, Lever, Motion, Usb, Alarm, Message };

void powerBegin();
void powerGaugeBegin();         // only the battery gauge (beacon boots: no display)
void powerService();             // call often; inputPoll() does
void powerActivity();            // the user did something: restart the idle timer
void powerMotion(float x, float y, float z);  // tilt apps: activity if the board moved
void powerKeepAwake(bool on);    // e.g. while a video plays
void powerScreenTimeout(uint32_t ms);  // override for the current screen, 0 = Settings
void powerApplyBrightness();
const BatteryInfo &battery();
float batterySoc(float volts);   // % of charge for a resting cell voltage (the gauge's table)
const char *chargeStateName(ChargeState s);
void powerOff();                 // on USB this shows the charging screen instead

struct PowerStats {
  uint32_t asleepMs;   // total time light-sleeping / blanked
  uint32_t wakes;      // screen wakes
  WakeReason lastWake;
  uint32_t lightSleepMs;  // time actually in light sleep (the chip stopped)
  uint32_t packetWakes;   // light sleeps ended by the LoRa radio (DIO1)
  uint32_t timerWakes;    // ... by the timer (log sample, mesh timers, checks)
};
// Light sleep is off: why ("Bluetooth on", "WiFi on", "USB in", "PC connected"), or nullptr.
const char *sleepBlocker();
const PowerStats &powerStats();
const char *wakeReasonName(WakeReason why);
