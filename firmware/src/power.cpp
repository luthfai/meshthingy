// Battery gauge and power saving (see power.h).
//
// The BQ24072's CHG output isn't wired to the MCU, so the gauge works from two
// lines: IO17 (PGOOD through D3: low while USB is in) and VSYS. On battery VSYS
// is the cell voltage. On USB the charger holds VSYS at VBAT + 225 mV (+/-75 mV),
// and while charging VBAT itself sits above the cell's resting voltage by the
// charge current times the cell's resistance (~0.1 V at 890 mA). Neither is known
// well enough to subtract, so the gap is measured instead: the cell's voltage
// can't jump, only VSYS can, so after plugging in (or battery care switching the
// current) the gauge holds the last estimate, then takes VSYS minus that as the
// offset. "Charging" therefore only ever means "IO17 reads low".
//
// That offset only holds at constant current. Once the cell's terminal reaches
// 4.2 V the charger holds it there and the current tapers, so VSYS goes flat
// while the cell keeps filling. From then on the gauge runs a model: the
// current is (4.2 V - resting voltage) / R, integrated over the capacity
// (pins.h), until it falls to the charger's 10 % termination. R is learned
// from the offset at a constant-current plug-in. With a high-resistance cell
// (0.35 ohm on the first board) this phase starts around 60 %, so a fixed time
// after the plateau won't do.
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <math.h>
#include "apps.h"
#include "ble.h"
#include "clock.h"
#include "display.h"
#include "history.h"
#include "hw.h"
#include "input.h"
#include "mesh.h"
#include "net.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "sound.h"

namespace {

constexpr float USB_REG_V = 0.225f;      // VSYS - VBAT on USB, with no charge current
constexpr float USB_OFFSET_V = 0.33f;    // VSYS - cell while charging, until measured
constexpr float MIN_OFFSET_V = 0.10f;    // less than this: VSYS didn't step, not a real plug-in
constexpr float MAX_OFFSET_V = 0.95f;    // 0.3 V regulation + 0.8 ohm x 0.89 A
constexpr uint32_t SETTLE_MS = 5000;     // after a power-path change, before measuring the offset
constexpr float TOP_V = 4.30f;           // VSYS this high and no longer rising: constant voltage
constexpr float FLAT_V = 0.004f;         // "no longer rising": less than this over PLATEAU_MIN
constexpr int PLATEAU_MIN = 3;
constexpr float CV_V = 4.20f;            // the charger's cell regulation voltage (VBAT(REG))
constexpr float CHARGE_A = CHARGE_CURRENT_MA / 1000.0f;
constexpr float CAPACITY_AS = BATT_CAPACITY_MAH * 3.6f;  // ampere-seconds
constexpr float TERM_FRACTION = 0.10f;   // BQ24072 ends the charge at 10 % of ICHG (TD to GND)
constexpr float CC_MARGIN_V = 0.01f;     // terminal this far below 4.2 V: still constant current
constexpr float MIN_R = 0.03f, MAX_R = 0.80f;
constexpr uint32_t CV_MAX_MS = 4 * 3600 * 1000UL;  // the model's backstop
constexpr float RECHARGE_V = 4.05f;      // judged from VSYS - USB_REG_V
constexpr uint32_t PERCENT_STEP_MS = 4000;  // the shown percentage moves at most 1 per this
constexpr uint32_t RESYNC_MS = 60000;    // after USB in / out it may move either way
constexpr float CARE_STOP_V = 4.00f;    // battery care: pause charging around 80 %
constexpr float CARE_RESUME_V = 3.90f;
constexpr float LOW_V = 3.50f;
constexpr float EMPTY_V = 3.30f;
constexpr int EMPTY_READINGS = 6;       // 3 s below EMPTY_V, so a load spike doesn't count
constexpr uint32_t BATTERY_PERIOD_MS = 500;
constexpr uint32_t LOW_WARN_EVERY_MS = 5 * 60 * 1000;
constexpr uint32_t DIM_BEFORE_MS = 8000;    // dim this long before the screen goes off
constexpr uint32_t GLANCE_MS = 6000;        // screen time after a motion / USB wake
constexpr uint32_t MESSAGE_GLANCE_MS = 15000;  // ...after a mesh message woke it, to read it
constexpr uint32_t SLEEP_CHECK_MS = 60000;  // light sleep wakes at least this often
constexpr uint32_t MOTION_POLL_MS = 2000;   // fallback when INT1 can't be armed
constexpr uint32_t USB_POLL_MS = 5000;      // when IO17 can't wake the chip (UsbWatch::Poll)
// Motion wakes nobody follows up (walking with it in a pocket): after this many
// in a row, motion wake pauses for a while so the screen doesn't keep lighting.
constexpr int MAX_UNUSED_GLANCES = 2;
constexpr uint32_t MOTION_PAUSE_MS = 5 * 60 * 1000;
constexpr float MOTION_POLL_G = 0.15f;
constexpr float MOTION_ACTIVITY_G = 0.08f;  // powerMotion(): this much counts as use

// Resting Li-ion voltage -> state of charge
struct OcvPoint {
  float volts;
  uint8_t percent;
};
const OcvPoint OCV[] = {
    {3.30f, 0},  {3.61f, 5},  {3.69f, 10}, {3.73f, 20}, {3.77f, 30}, {3.80f, 40},
    {3.84f, 50}, {3.87f, 60}, {3.95f, 70}, {4.02f, 80}, {4.11f, 90}, {4.20f, 100},
};

BatteryInfo info = {};
float vsysFiltered = 0;
float usbOffset = USB_OFFSET_V;
float heldCell = 0;
int usbVotes = 0;
uint32_t settleFrom = 0;   // nonzero: VSYS stepped, info.cell held at heldCell
uint32_t pathChangedAt = 0;
bool wasCharging = true;
bool full = false;
float minuteSum = 0;       // VSYS one-minute averages, to spot the plateau
int minuteCount = 0;
uint32_t minuteAt = 0;
float minuteAvg[PLATEAU_MIN + 1] = {};
int minutes = 0;
uint32_t cvSince = 0;      // when the constant-voltage phase began, 0 = not yet
float cvSoc = 0;           // the model's state of charge (OCV-table %) since then
uint32_t cvAt = 0;         // the model's last step
float cellR = BATT_R_OHM;  // the cell's resistance (ohm), relearned at plug-in
int shown = -1;          // displayed percentage, -1 until the first reading
uint32_t stepAt = 0;
uint32_t batteryAt = 0;
uint32_t lowWarnedAt = 0;
int emptyCount = 0;

uint32_t lastActivity = 0;
uint32_t glanceUntil = 0;  // nonzero: woken by motion, back to sleep then unless used
bool glanceByMotion = false;
int unusedGlances = 0;
uint32_t screenOverride = 0;
bool keepAwake = false;
bool dimmed = false;
bool busy = false;
float motionRef[3] = {0, 0, 1};
PowerStats stats = {};

constexpr size_t OCV_N = sizeof OCV / sizeof OCV[0];

float socFor(float v) {
  if (v <= OCV[0].volts) return 0;
  for (size_t i = 1; i < OCV_N; i++) {
    if (v < OCV[i].volts) {
      float t = (v - OCV[i - 1].volts) / (OCV[i].volts - OCV[i - 1].volts);
      return OCV[i - 1].percent + t * (OCV[i].percent - OCV[i - 1].percent);
    }
  }
  return 100;
}

int percentFor(float v) { return (int)lroundf(socFor(v)); }

float voltsFor(float soc) {
  if (soc <= 0) return OCV[0].volts;
  for (size_t i = 1; i < OCV_N; i++) {
    if (soc < OCV[i].percent) {
      float t = (soc - OCV[i - 1].percent) / (OCV[i].percent - OCV[i - 1].percent);
      return OCV[i - 1].volts + t * (OCV[i].volts - OCV[i - 1].volts);
    }
  }
  return OCV[OCV_N - 1].volts;
}

// One step of the constant-voltage model; returns the cell's resting voltage.
// Sets `full` when the current falls to the charger's termination threshold.
float cvModelStep() {
  uint32_t now = millis();
  float dt = (now - cvAt) / 1000.0f;
  cvAt = now;
  float rest = voltsFor(cvSoc);
  float amps = constrain((CV_V - rest) / cellR, 0.0f, CHARGE_A);
  cvSoc = min(100.0f, cvSoc + 100.0f * amps * dt / CAPACITY_AS);
  if (amps < TERM_FRACTION * CHARGE_A || now - cvSince >= CV_MAX_MS) {
    if (!full) Serial.printf("Battery: charged (model: %.0f mA, %.2f V)\n", amps * 1000, rest);
    full = true;
  }
  return voltsFor(cvSoc);
}

// The shown percentage follows the estimate 1 % at a time: on battery only down
// (the voltage recovers whenever the load drops), while charging only up, and
// for a while after USB goes in or out either way, while the cell settles. With
// USB not sensed (USB_SENSE 0) it goes either way: plugged in, VSYS reads high.
void updatePercent(int target) {
  if (shown < 0) {
    shown = target;
  } else if (target != shown && millis() - stepAt >= PERCENT_STEP_MS) {
    bool up = target > shown;
    bool settling = millis() - pathChangedAt < RESYNC_MS;
    // With USB_SENSE 0 charging can't be seen, so the reading must be free to rise.
    bool allowed = !USB_SENSE || settling || info.state == ChargeState::Held ||
                   (up ? info.state != ChargeState::Battery : info.state == ChargeState::Battery);
    if (allowed) {
      shown += up ? 1 : -1;
      stepAt = millis();
    }
  }
  info.percent = shown;
}

// Once the cell reaches 4.2 V the charger holds it there and the current tapers,
// so info.cell (which assumes the plug-in current) stalls short of full. VSYS
// stops rising at that point: watch its one-minute averages for the plateau.
// (VSYS - 225 mV can't be used for "full": the charge current lifts it past
// 4.15 V at around 80 %.)
void trackPlateau(bool reset) {
  if (reset) {
    minuteSum = 0;
    minuteCount = 0;
    minutes = 0;
    minuteAt = millis();
    cvSince = 0;
    return;
  }
  minuteSum += vsysFiltered;
  minuteCount++;
  if (millis() - minuteAt < 60000) return;
  minuteAt = millis();
  minuteAvg[minutes++ % (PLATEAU_MIN + 1)] = minuteSum / minuteCount;
  minuteSum = 0;
  minuteCount = 0;
  if (cvSince || minutes <= PLATEAU_MIN) return;
  float newest = minuteAvg[(minutes - 1) % (PLATEAU_MIN + 1)];
  float oldest = minuteAvg[minutes % (PLATEAU_MIN + 1)];
  if (newest >= TOP_V && newest - oldest < FLAT_V) {
    cvSince = millis() - PLATEAU_MIN * 60000UL;
    cvAt = millis();
    cvSoc = socFor(vsysFiltered - usbOffset);  // the cell estimate so far
    Serial.printf("Battery: constant-voltage phase, VSYS %.3f V, cell ~%.2f V, R %.2f ohm\n", newest,
                  vsysFiltered - usbOffset, cellR);
  }
}

// No battery fitted: the board lives on USB. There's nothing to gauge; the
// charger stays enabled (its battery detection makes VSYS hop between about
// 3.4 and 4.4 V, both fine for the buck), and it reports external power.
void updateExternal() {
  float v = batteryVolts();
  vsysFiltered = vsysFiltered == 0 ? v : vsysFiltered + (v - vsysFiltered) * 0.2f;
  if (!chargeEnabled()) chargeEnable(true);
  info.vsys = info.cell = vsysFiltered;
  info.usb = true;
  info.state = ChargeState::External;
  info.percent = shown = 100;
}

// Returns true if USB was plugged in or out since the last call.
bool updateBattery() {
  if (settings.noBattery) {
    updateExternal();
    return false;
  }
  bool usb = usbPresent();
  bool charging = chargeEnabled();
  float v = batteryVolts();
  bool first = vsysFiltered == 0;
  // A change counts once it's read twice in a row: a stray one would be taken
  // for a plug-in and spoil the offset measurement. Until then the reading is
  // left out entirely, as VSYS may already have stepped.
  if (first || usb == info.usb) {
    usbVotes = 0;
  } else if (++usbVotes < 2) {
    return false;
  }
  bool changed = !first && usb != info.usb;
  if (first) {
    vsysFiltered = v;
  } else if (changed || (usb && charging != wasCharging)) {
    // VSYS steps by design here; don't smooth that in
    vsysFiltered = v;
    pathChangedAt = millis();
    if (changed) full = false;
    heldCell = info.cell;
    settleFrom = usb ? millis() : 0;
    trackPlateau(true);
  } else {
    vsysFiltered += (v - vsysFiltered) * 0.2f;
  }
  wasCharging = charging;
  info.usb = usb;
  info.vsys = vsysFiltered;
  if (changed) Serial.printf("Power:   USB %s (IO17 %d mV, VSYS %.2f V)\n", usb ? "in" : "out", usbPinMillivolts(), v);

  if (settleFrom && millis() - settleFrom >= SETTLE_MS) {
    float measured = vsysFiltered - heldCell;
    bool ok = measured >= MIN_OFFSET_V && measured <= MAX_OFFSET_V;
    if (ok) usbOffset = measured;
    // At constant current the step above 225 mV is the charge current times the
    // cell's resistance: learn it (not once the terminal is near 4.2 V, where
    // the current is already tapering).
    if (ok && chargeEnabled() && vsysFiltered - USB_REG_V < CV_V - CC_MARGIN_V) {
      float r = (measured - USB_REG_V) / CHARGE_A;
      if (r >= MIN_R && r <= MAX_R) cellR = r;
      Serial.printf("Battery: cell resistance %.2f ohm%s\n", r, r == cellR ? "" : " (implausible, kept)");
    }
    settleFrom = 0;
    Serial.printf("Battery: VSYS %.2f V, cell %.2f V, offset %.3f V%s\n", vsysFiltered, heldCell, measured,
                  ok ? "" : " (implausible, kept the old one)");
  }
  info.cell = !usb ? vsysFiltered : settleFrom ? heldCell : vsysFiltered - usbOffset;
  if (usb && !settleFrom) {
    trackPlateau(false);
    // constant voltage: VSYS is flat, the model says how full the cell is
    if (cvSince && chargeEnabled()) info.cell = max(info.cell, cvModelStep());
  }

  if (!usb) {
    if (!chargeEnabled()) chargeEnable(true);
    info.state = ChargeState::Battery;
  } else {
    if (!settings.chargeLimit) {
      if (!chargeEnabled()) chargeEnable(true);
    } else if (info.cell >= CARE_STOP_V) {
      chargeEnable(false);
    } else if (info.cell <= CARE_RESUME_V) {
      chargeEnable(true);
    }
    if (full && vsysFiltered - USB_REG_V < RECHARGE_V) {
      full = false;  // the cell is being drawn on: a new charge cycle
      trackPlateau(true);
    }
    info.state = !chargeEnabled() ? ChargeState::Held : full ? ChargeState::Full : ChargeState::Charging;
  }
  int target = percentFor(info.cell);
  if (info.state == ChargeState::Charging) target = min(target, 99);
  if (info.state == ChargeState::Full) target = 100;
  updatePercent(target);
  return changed;
}

void setDim(bool on) {
  dimmed = on;
  oled.setContrast(on ? 0 : BRIGHTNESS[settings.brightness]);
}

uint32_t screenTimeoutMs() {
  return screenOverride ? screenOverride : SCREEN_OFF_S[settings.screenOff] * 1000UL;
}

bool leverActive() {
  return digitalRead(PIN_LEVER_PUSH) == LOW || digitalRead(PIN_LEVER_CW) == LOW ||
         digitalRead(PIN_LEVER_CCW) == LOW;
}

bool movedFrom(const float ref[3]) {
  float x, y, z;
  if (!accelReadG(x, y, z)) return false;
  return fabsf(x - ref[0]) + fabsf(y - ref[1]) + fabsf(z - ref[2]) > MOTION_POLL_G;
}

// A mesh message worth showing: sound, a toast, the screen on.
void notifyMessage(const MeshMessage &m) {
  char name[12], text[40], line[48];
  meshNodeName(m.from, name, sizeof name);
  uiPlainText(text, sizeof text, m.text);
  snprintf(line, sizeof line, "%s: %s", name, text);
  uiToast(line, 4000);
  uiMessageAlert();
}

// Cuts the power latch. Returns only if something else keeps the board on
// (USB, or the lever still held).
void cutPower(const char *why) {
  Serial.printf("Power:   off (%s)\n", why);
  meshSave();
  historySave();
  DisplayLandscape landscape;
  oled.setPowerSave(0);
  setDim(false);
  oled.clearBuffer();
  uiIcon(56, 8, ICON_POWER);
  oled.setFont(FONT_BOLD);
  uiCenter(44, why);
  oled.sendBuffer();
  uiPowerOff();
  delay(1500);
  oled.setPowerSave(1);
  setLed(false);
  powerHold(false);
  delay(1500);
  powerHold(true);
}

// Light sleep until the lever, USB (if it can wake us), motion, a LoRa packet
// (DIO1) or the timer (ms) wakes the chip. None means the timer or a packet:
// the caller services the mesh and decides.
WakeReason lightSleep(uint32_t ms, bool motionInt, UsbWatch usb) {
  const gpio_num_t lever[] = {(gpio_num_t)PIN_LEVER_PUSH, (gpio_num_t)PIN_LEVER_CW, (gpio_num_t)PIN_LEVER_CCW};
  // Outputs that must not move while the pads sleep: losing IO9 would cut the power.
  const gpio_num_t held[] = {(gpio_num_t)PIN_POWER_HOLD, (gpio_num_t)PIN_GPS_EN, (gpio_num_t)PIN_LORA_CS,
                             (gpio_num_t)PIN_LORA_RESET, (gpio_num_t)PIN_CHARGE_EN};

  for (gpio_num_t p : lever) gpio_wakeup_enable(p, GPIO_INTR_LOW_LEVEL);
  if (usb == UsbWatch::Wake) {
    gpio_wakeup_enable((gpio_num_t)PIN_USB_PRESENT, GPIO_INTR_LOW_LEVEL);
  } else if (usb == UsbWatch::Poll) {
    // its pull-up would only feed the D3 / D4 leak (~50 uA); the caller polls instead
    gpio_pullup_dis((gpio_num_t)PIN_USB_PRESENT);
  }
  if (motionInt) gpio_wakeup_enable((gpio_num_t)PIN_ACCEL_INT, GPIO_INTR_HIGH_LEVEL);
  bool radio = meshActive();
  if (radio) gpio_wakeup_enable((gpio_num_t)PIN_LORA_DIO1, GPIO_INTR_HIGH_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
  for (gpio_num_t p : held) gpio_hold_en(p);

  uint32_t slept = millis();
  esp_light_sleep_start();
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  stats.lightSleepMs += millis() - slept;
  if (cause == ESP_SLEEP_WAKEUP_TIMER) stats.timerWakes++;

  for (gpio_num_t p : held) gpio_hold_dis(p);
  for (gpio_num_t p : lever) gpio_wakeup_disable(p);
  gpio_wakeup_disable((gpio_num_t)PIN_USB_PRESENT);
  if (usb == UsbWatch::Poll) gpio_pullup_en((gpio_num_t)PIN_USB_PRESENT);
  gpio_wakeup_disable((gpio_num_t)PIN_ACCEL_INT);
  if (radio) gpio_wakeup_disable((gpio_num_t)PIN_LORA_DIO1);
  hwClearWakeInterrupts();  // or a later pinMode() turns the level types into a storm
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);

  if (cause != ESP_SLEEP_WAKEUP_GPIO) return WakeReason::None;
  if (leverActive()) return WakeReason::Lever;
  if (usbPresent()) return WakeReason::Usb;
  if (motionInt && accelIntActive()) return WakeReason::Motion;
  if (radio && digitalRead(PIN_LORA_DIO1) == HIGH) {
    stats.packetWakes++;
    return WakeReason::None;
  }
  return WakeReason::Lever;  // a tap too short to still see
}

void sleepNow() {
  uint32_t start = millis();
  Serial.println("Power:   screen off");
  oled.setPowerSave(1);
  setLed(false);
  bool gpsWasOn = gpsPowered();
  if (settings.gpsMode != GPS_ALWAYS && !usbPresent()) gpsPower(false);

  bool motionInt = false, motionPoll = false;
  float ref[3];
  auto armMotion = [&] {
    motionInt = accelWakeArm(MOTION_THRESHOLD[settings.motionSens]);
    motionPoll = !motionInt && accelReadG(ref[0], ref[1], ref[2]);
  };
  bool motionPaused = unusedGlances >= MAX_UNUSED_GLANCES;
  if (settings.wakeOnMotion && !motionPaused) armMotion();

  WakeReason why = WakeReason::None;
  MeshMessage message;
  bool wasUsb = usbPresent();
  uint32_t polledAt = millis();
  while (why == WakeReason::None) {
    if (millis() - batteryAt >= BATTERY_PERIOD_MS) {
      batteryAt = millis();
      updateBattery();
    }
    sensorsUpdate();
    historyService();
    clockService();
    meshService();
    bleService();
    netService();
    if (meshTakeAlert(message)) {
      why = WakeReason::Message;
      break;
    }
    if (timerAlarmDue()) {
      why = WakeReason::Alarm;
      break;
    }
    bool usb = usbPresent();
    if (usb && !wasUsb) {
      why = WakeReason::Usb;
      break;
    }
    wasUsb = usb;

    if (sleepBlocker()) {
      // No light sleep: it would drop USB serial or the Bluetooth link. Just
      // watch the inputs (the mesh is serviced above, every 20 ms).
      if (leverActive()) {
        why = WakeReason::Lever;
      } else if (motionInt && accelIntActive()) {
        why = WakeReason::Motion;
      } else if (motionPoll && millis() - polledAt >= MOTION_POLL_MS) {
        polledAt = millis();
        if (movedFrom(ref)) why = WakeReason::Motion;
      } else {
        setLed(info.state == ChargeState::Charging && millis() % 3000 < 30);  // charging blink
        delay(20);
      }
      continue;
    }

    if (gpsPowered() && settings.gpsMode != GPS_ALWAYS) gpsPower(false);  // USB just went away
    if (!settings.noBattery && info.cell < EMPTY_V) cutPower("Battery empty");
    // Auto off would take the node off the mesh: only without the radio
    uint32_t autoOff = meshActive() ? 0 : AUTO_OFF_MIN[settings.autoOff] * 60000UL;
    uint32_t asleep = millis() - start;
    if (autoOff && asleep >= autoOff) {
      cutPower("Auto power off");
      start = millis();  // still running: USB or the lever keeps us on
      continue;
    }

    if (motionPaused && asleep >= MOTION_PAUSE_MS) {
      motionPaused = false;
      unusedGlances = 0;
      if (settings.wakeOnMotion) armMotion();
    }

    uint32_t ms = min(SLEEP_CHECK_MS, historyDueInMs());
    if (timerMsLeft()) ms = min(ms, timerMsLeft());
    if (autoOff) ms = min(ms, autoOff - asleep);
    if (motionPaused && settings.wakeOnMotion) ms = min(ms, MOTION_PAUSE_MS - asleep);
    if (motionPoll) ms = min(ms, MOTION_POLL_MS);
    ms = min(ms, meshDueInMs());
    UsbWatch watch = usbWatch();
    if (watch == UsbWatch::Poll) ms = min(ms, USB_POLL_MS);  // the loop's usbPresent() catches it
    why = lightSleep(max(ms, (uint32_t)10), motionInt, watch);
    if (why == WakeReason::None && motionPoll && movedFrom(ref)) why = WakeReason::Motion;
  }

  if (settings.wakeOnMotion) accelWakeDisarm();
  if (gpsWasOn) gpsPower(true);
  setLed(false);
  oled.setPowerSave(0);
  setDim(false);
  inputIgnoreUntilReleased();

  stats.asleepMs += millis() - start;
  stats.wakes++;
  stats.lastWake = why;
  lastActivity = millis();
  glanceUntil = (why == WakeReason::Motion || why == WakeReason::Usb) ? millis() + GLANCE_MS
                : why == WakeReason::Message                         ? millis() + MESSAGE_GLANCE_MS
                                                                     : 0;
  glanceByMotion = why == WakeReason::Motion;
  Serial.printf("Power:   awake (%s) after %lu s\n", wakeReasonName(why), (millis() - start) / 1000);
  if (why == WakeReason::Message) notifyMessage(message);
}

void idleTick() {
  if (soundPlaying()) return;  // light sleep would freeze a melody mid-note
  uint32_t timeout = screenTimeoutMs();
  if (keepAwake || timeout == 0) {
    glanceUntil = 0;
    if (dimmed) setDim(false);
    return;
  }
  if (glanceUntil) {
    if ((int32_t)(millis() - glanceUntil) >= 0) {
      glanceUntil = 0;
      if (glanceByMotion) unusedGlances++;
      sleepNow();
    }
    return;
  }
  uint32_t idle = millis() - lastActivity;
  uint32_t dimAt = timeout > 2 * DIM_BEFORE_MS ? timeout - DIM_BEFORE_MS : timeout / 2;
  if (idle >= timeout) {
    sleepNow();
  } else if (idle >= dimAt && !dimmed) {
    setDim(true);
  }
}

void checkBattery(bool usbChanged) {
  if (usbChanged) {
    if (info.usb) {
      uiToast("Charging");
      if (settings.sound) {
        beep(BUZZER_HZ * 3 / 4, 30);
        beep(BUZZER_HZ, 40);
      }
    } else {
      uiToast("On battery");
    }
    powerActivity();
  }
  if (info.usb) {
    emptyCount = 0;
    return;
  }
  emptyCount = info.cell < EMPTY_V ? emptyCount + 1 : 0;
  if (emptyCount >= EMPTY_READINGS) {
    cutPower("Battery empty");
    emptyCount = 0;
  } else if (info.cell < LOW_V && (!lowWarnedAt || millis() - lowWarnedAt >= LOW_WARN_EVERY_MS)) {
    lowWarnedAt = millis();
    uiToast("Battery low", 3000);
    powerActivity();
    uiAlert();
  }
}

}  // namespace

float batterySoc(float volts) { return socFor(volts); }

void powerGaugeBegin() {
  updateBattery();
  batteryAt = millis();
}

void powerBegin() {
  powerGaugeBegin();
  lastActivity = millis();
  powerApplyBrightness();
  if (settings.gpsMode == GPS_OFF) gpsPower(false);
  Serial.printf("Battery: VSYS %.2f V, cell ~%.2f V, %d %%, %s, IO17 %d mV\n", info.vsys, info.cell, info.percent,
                chargeStateName(info.state), usbPinMillivolts());
}

void powerService() {
  sensorsUpdate();
  if (busy) return;  // re-entered from inside one of the services below
  busy = true;
  if (millis() - batteryAt >= BATTERY_PERIOD_MS) {
    batteryAt = millis();
    checkBattery(updateBattery());
  }
  historyService();
  clockService();
  gpsService();
  meshService();
  bleService();
  netService();  // web page and OTA (WiFi: Always keeps it on outside the app)
  busy = false;
  displayOrientService();
  // Screens these open (the alarm, the birthday greeting and cake) poll the
  // lever, which comes back here: the services above keep running, these don't
  // stack, and the screen doesn't go off under them.
  static bool modal = false;
  if (modal) return;
  modal = true;
  MeshMessage message;
  if (meshTakeAlert(message)) {
    powerActivity();
    notifyMessage(message);
  }
  if (timerAlarmDue()) {
    powerActivity();
    timerRing();
  }
  birthdayService();
  idleTick();
  modal = false;
}

void powerActivity() {
  lastActivity = millis();
  glanceUntil = 0;
  unusedGlances = 0;
  if (dimmed) setDim(false);
}

void powerMotion(float x, float y, float z) {
  if (glanceUntil) return;  // jostling in a pocket mustn't turn a glance into "in use"
  if (fabsf(x - motionRef[0]) + fabsf(y - motionRef[1]) + fabsf(z - motionRef[2]) < MOTION_ACTIVITY_G) return;
  motionRef[0] = x;
  motionRef[1] = y;
  motionRef[2] = z;
  powerActivity();
}

void powerKeepAwake(bool on) {
  if (on == keepAwake) return;
  keepAwake = on;
  lastActivity = millis();
}

void powerScreenTimeout(uint32_t ms) {
  screenOverride = ms;
  lastActivity = millis();
}

void powerApplyBrightness() {
  if (!dimmed) oled.setContrast(BRIGHTNESS[settings.brightness]);
}

const BatteryInfo &battery() { return info; }

const char *chargeStateName(ChargeState s) {
  switch (s) {
    case ChargeState::Charging: return "Charging";
    case ChargeState::Full: return "Charged";
    case ChargeState::Held: return "Care hold";
    case ChargeState::External: return "USB power";
    default: return "On battery";
  }
}

const PowerStats &powerStats() { return stats; }

const char *sleepBlocker() {
  if (bluetoothOn()) return "Bluetooth on";
  if (netMode() != NetMode::Off) return "WiFi on";
  if (usbPresent()) return "USB in";
  if (pcConnected()) return "PC connected";
  return nullptr;
}

const char *wakeReasonName(WakeReason why) {
  switch (why) {
    case WakeReason::Lever: return "lever";
    case WakeReason::Motion: return "motion";
    case WakeReason::Usb: return "USB";
    case WakeReason::Alarm: return "alarm";
    case WakeReason::Message: return "message";
    default: return "-";
  }
}

void powerOff() {
  meshSave();
  historySave();
  if (usbPresent()) {
    chargeMode();
    restartToLauncher();
  }
  DisplayLandscape landscape;
  oled.setPowerSave(0);
  setDim(false);
  oled.clearBuffer();
  uiIcon(48, 2, ICON_POWER, 32);
  oled.setFont(FONT_BOLD);
  uiCenter(48, "Powering off");
  oled.setFont(FONT_SMALL);
  uiCenter(60, "release the lever");
  oled.sendBuffer();
  if (settings.haptics) vibrate(60);
  uiPowerOff();
  setLed(false);

  powerHold(false);
  // On battery the rail drops as soon as the lever is let go. If we're still
  // running after that, USB came in or the lever is still held.
  delay(2500);
  powerHold(true);
  if (usbPresent()) {
    chargeMode();
    restartToLauncher();
  }
}
