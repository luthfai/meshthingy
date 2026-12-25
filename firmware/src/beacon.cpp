// Deep-sleep beacon mode: the hardware side (see beacon.h).
// The decisions are in beacon_logic.cpp, which the host test covers.

#include <Arduino.h>
#include <esp_sleep.h>

#include "beacon.h"
#include "clock.h"
#include "display.h"
#include "hw.h"
#include "mesh.h"
#include "mesh/lora.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "ui.h"
#include "history.h"

namespace {

// Survives deep sleep only: the bootloader reloads it on any other reset.
RTC_DATA_ATTR BeaconState rtc;

constexpr uint32_t FIRST_SLEEP_MS = 1000;    // entry -> first beacon
constexpr uint32_t LISTEN_MS = 8000;         // at least this long on the air per window
constexpr uint32_t GPS_WAIT_MS = 45000;      // budget for a fix (worst case, cold)
constexpr uint32_t TX_WAIT_MS = 30000;       // after the last queued packet
constexpr uint32_t MIN_SLEEP_MS = 10000;

BeaconWake wakeCause() {
  switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_TIMER: return BeaconWake::Timer;
    case ESP_SLEEP_WAKEUP_EXT1: return BeaconWake::Ext1;
    default: return BeaconWake::Other;
  }
}

// Peripherals to their lowest state, then deep sleep (no return).
void sleepFor(uint32_t ms) {
  gpsPower(false);
  accelPowerDown();
  loraEnd();
  Serial.printf("Beacon:  sleeping %lu s\n", (unsigned long)(ms / 1000));
  hwDeepSleep(ms, !usbPresent());
}

bool readPose(float &x, float &y, float &z) {
  float sx = 0, sy = 0, sz = 0;
  for (int i = 0; i < 4; i++) {
    float ax, ay, az;
    if (!accelReadG(ax, ay, az)) return false;
    sx += ax;
    sy += ay;
    sz += az;
    delay(15);
  }
  x = sx / 4;
  y = sy / 4;
  z = sz / 4;
  return true;
}

// One screenless beacon boot. Returns only if the battery is empty and the
// power stayed on anyway (the lever held): then the normal boot follows.
void beaconWindow() {
  uint32_t start = millis();
  uint8_t interval = beaconIntervalMin(settings.beaconInterval);
  if (!interval) interval = BEACON_MIN[BEACON_DEFAULT];  // changed under us: keep going
  Serial.printf("Beacon:  window %lu, %lu min since entry\n", (unsigned long)rtc.count + 1,
                (unsigned long)rtc.minutes);

  // An empty cell: switch off for good (two reads: one low reading can be a glitch).
  if (!usbPresent() && beaconBatteryEmpty((int)(batteryVolts() * 1000))) {
    delay(1000);
    if (beaconBatteryEmpty((int)(batteryVolts() * 1000))) {
      Serial.println("Beacon:  battery empty, power off");
      rtc.magic = 0;
      powerHold(false);
      delay(1500);
      powerHold(true);  // still here (lever held?): carry on with a normal boot
      return;
    }
  }

  sensorsBegin();  // I2C (BME280, LIS3DSH) and the GPS UART; the display stays off
  powerGaugeBegin();
  if (rtc.clockOk) clockResume();

  delay(30);  // a few accelerometer samples at 100 Hz
  float x = 0, y = 0, z = 0;
  bool pose = readPose(x, y, z);
  float threshold = MOTION_THRESHOLD[settings.motionSens] * 0.0156f;
  bool moved = pose && beaconMoved(rtc, x, y, z, threshold);
  bool sharing = settings.sharePos != SHARE_OFF;
  bool wantFix = beaconWantsFix(rtc, settings.beaconPos, moved, sharing);
  gpsPower(wantFix);

  meshBegin();
  if (!meshActive()) {
    Serial.printf("Beacon:  mesh %s, nothing sent\n", meshStatus());
    beaconWindowDone(rtc, interval, false);
    sleepFor((uint32_t)interval * 60000);
  }
  meshHoldBroadcasts();
  bool nodeInfo = beaconNodeInfoDue(rtc);
  if (nodeInfo) meshAnnounce();
  meshSendTelemetry();

  bool positionDone = false, gotFix = false;
  uint32_t queuedAt = millis();
  while (true) {
    sensorsUpdate();
    clockService();
    meshService();
    uint32_t now = millis();
    if (!positionDone && (!wantFix || gpsHasFix() || now - start >= GPS_WAIT_MS)) {
      positionDone = true;
      if (wantFix && gpsHasFix()) {
        const Readings &r = sensorsRead();
        beaconRecordFix(rtc, r.lat, r.lng, r.altM);
        gotFix = true;
      }
      gpsPower(false);
      if (sharing && rtc.hasFix && meshSendPosition(rtc.lat, rtc.lng, rtc.alt, gotFix)) queuedAt = millis();
    }
    bool sent = positionDone && !meshTxPending();
    if (sent && now - start >= LISTEN_MS) break;
    if (positionDone && now - queuedAt >= TX_WAIT_MS) break;  // duty cycle or a busy channel
    delay(10);
  }

  // A wanted fix that failed keeps the old pose, so a move still counts next time.
  if (pose && !(wantFix && !gotFix)) {
    rtc.hasPose = true;
    rtc.ax = x;
    rtc.ay = y;
    rtc.az = z;
  }
  if (clockValid()) rtc.clockOk = true;
  beaconWindowDone(rtc, interval, nodeInfo);
  meshSave();
  uint32_t took = millis() - start;
  const MeshStats &s = meshStats();
  Serial.printf("Beacon:  done in %lu ms: fix %s%s, moved %d, rx %lu, tx %lu, %d %%\n", (unsigned long)took,
                wantFix ? (gotFix ? "new" : "failed") : "not wanted", rtc.hasFix ? "" : " (none yet)", moved,
                (unsigned long)s.rx, (unsigned long)s.tx, battery().percent);
  uint32_t ms = (uint32_t)interval * 60000;
  sleepFor(ms > took + MIN_SLEEP_MS ? ms - took : MIN_SLEEP_MS);
}

}  // namespace

bool beaconArmed() { return beaconValid(rtc); }

void beaconStart() {
  uint8_t interval = beaconIntervalMin(settings.beaconInterval);
  if (!interval) {
    uiToast("Settings: Beacon every");
    return;
  }
  if (!meshActive()) {
    uiToast("Mesh radio is off");
    return;
  }
  const BatteryInfo &b = battery();
  if (!b.usb && b.percent < 10) {
    uiToast("Battery too low");
    return;
  }

  char line[26];
  snprintf(line, sizeof line, "Beacon every %u min", interval);
  oled.clearBuffer();
  uiHeader("Beacon mode");
  oled.setFont(FONT_SMALL);
  oled.drawStr(0, 24, line);
  oled.drawStr(0, 34, "Screen and Bluetooth off");
  oled.drawStr(0, 44, "Push the lever to wake");
  uiSend();
  meshSave();
  historySave();  // a lever wake later is a cold boot: the log comes back from flash
  delay(2500);
  // The push that confirmed must be over, or it would wake the chip at once.
  for (uint32_t t = millis(); digitalRead(PIN_LEVER_PUSH) == LOW && millis() - t < 5000;) delay(10);
  delay(50);
  oled.setPowerSave(1);  // the OLED stays powered through deep sleep

  rtc = beaconArm(clockValid());
  Serial.printf("Beacon:  on, every %u min\n", interval);
  sleepFor(FIRST_SLEEP_MS);
}

bool beaconBoot(uint32_t &sent) {
  bool deepSleepWake = esp_reset_reason() == ESP_RST_DEEPSLEEP;
  switch (beaconBootAction(rtc, deepSleepWake, wakeCause())) {
    case BeaconBoot::Beacon:
      beaconWindow();  // returns only after an empty-battery cut that didn't take
      return false;
    case BeaconBoot::Exit:
      sent = rtc.count;
      Serial.printf("Beacon:  off (lever / USB), %lu sent\n", (unsigned long)sent);
      rtc.magic = 0;
      return true;
    case BeaconBoot::Normal:
    default:
      if (beaconValid(rtc)) Serial.println("Beacon:  off (reset)");
      rtc.magic = 0;
      return false;
  }
}
