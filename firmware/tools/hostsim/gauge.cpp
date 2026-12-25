// Replays plug-in / charge / unplug against the real gauge in power.cpp, with a
// modelled cell and BQ24072 (CC then CV at 4.2 V). Prints the real charge next to
// what the screen would show. Usage: gauge [mode] [charger offset V] [cell R ohm] [mAh]
// (defaults 0.225 V, 0.35 ohm, 1500 mAh: as measured on the first board)
//   n  normal charge, then unplug        c  same with Battery care on
//   s  IO17 stays "USB" after unplug     g  one / two stray USB readings on battery
#include <Arduino.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "ui.h"

static uint32_t now = 1000;
SerialStub Serial;
uint32_t millis() { return now; }
void delay(uint32_t ms) { now += ms; }
void delayMicroseconds(uint32_t) {}
void digitalWrite(int, int) {}
int digitalRead(int) { return HIGH; }
void pinMode(int, int) {}
void tone(int, unsigned) {}
void noTone(int) {}

// The board: a cell (state of charge soc on the gauge's resting-voltage table,
// resistance R) and the charger, constant current until the cell's terminal
// reaches 4.2 V, then constant voltage until the current falls to 10 %.
static const float OCV_V[] = {3.30f, 3.61f, 3.69f, 3.73f, 3.77f, 3.80f, 3.84f, 3.87f, 3.95f, 4.02f, 4.11f, 4.20f};
static const int OCV_P[] = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
static float soc = 53;               // % (3.85 V)
static float ocv = 3.85f;
static float R = 0.35f;
static float capAs = 1500 * 3.6f;
static const float ICHG = 0.89f;
static const float LOAD = 0.06f;
static float reg = 0.225f;           // this charger's VSYS - VBAT
static float current = 0;
static bool plugged = false, pinStuck = false, ce = true, terminated = false;
static float ocvOf(float p) {
  if (p <= 0) return OCV_V[0];
  for (int i = 1; i < 12; i++)
    if (p < OCV_P[i]) return OCV_V[i - 1] + (p - OCV_P[i - 1]) / (OCV_P[i] - OCV_P[i - 1]) * (OCV_V[i] - OCV_V[i - 1]);
  return OCV_V[11];
}
static int glitch = 0;  // stray readings left to inject
bool usbPresent() { if (glitch > 0) { glitch--; return !plugged; } return plugged || pinStuck; }
bool usbCanWake() { return false; }
int usbPinMillivolts() { return usbPresent() ? 470 : 3100; }
bool chargeEnabled() { return ce; }
void chargeEnable(bool on) { ce = on; }
static void step(float dt) {
  current = 0;
  if (!plugged || !ce || ocv < 4.1f) terminated = false;  // VRCH: a new cycle
  if (plugged && ce && !terminated) {
    current = ICHG;
    if (ocv + current * R > 4.2f) current = std::max(0.0f, (4.2f - ocv) / R);
    if (current < ICHG * 0.1f) {
      current = 0;
      terminated = true;
      printf("--- charger terminates at real %.1f%%\n", soc);
    }
    soc += 100 * current * dt / capAs;
  } else if (!plugged) {
    soc -= 100 * LOAD * dt / capAs;
  }
  ocv = ocvOf(soc);
}
float batteryVolts() { return plugged ? ocv + current * R + reg : ocv - LOAD * R; }
void powerHold(bool) {}
void beep(uint32_t, uint32_t) {}
void vibrate(uint32_t) {}
void setLed(bool) {}
void restartToLauncher() {}
BootMode hwBootMode() { return BootMode::Lever; }

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
void uiIcon(int, int, const Icon &, int) {}
void simFrame(const uint8_t *) {}
void uiCenter(int, const char *) {}
static const char *lastToast = "";
void uiToast(const char *t, uint32_t) { lastToast = t; }
void uiAlert() {}
void uiPowerOff() {}
void sensorsUpdate() {}
bool accelReadG(float &, float &, float &) { return false; }
bool accelWakeArm(uint8_t) { return false; }
void accelWakeDisarm() {}
bool accelIntActive() { return false; }
void gpsPower(bool) {}
bool gpsPowered() { return false; }
void historyService() {}
void historySave() {}
void hwClearWakeInterrupts() {}
void birthdayService() {}
bool soundPlaying() { return false; }
bool displayAllowPortrait(bool) { return false; }
void displayOrientService() {}
uint32_t historyDueInMs() { return 60000; }
void clockService() {}
void gpsService() {}
bool timerAlarmDue() { return false; }
uint32_t timerMsLeft() { return 0; }
void timerRing() {}
void chargeMode() {}
void inputIgnoreUntilReleased() {}
// The mesh, Bluetooth and USB-host parts of power.cpp, idle here
#include "ble.h"
#include "mesh.h"
void meshService() {}
bool meshTakeAlert(MeshMessage &) { return false; }
uint32_t meshDueInMs() { return UINT32_MAX; }
bool meshActive() { return false; }
void meshSave() {}
const char *meshNodeName(uint32_t, char *buf, size_t) { return buf; }
void bleService() {}
bool bluetoothOn() { return false; }
#include "net.h"
void netService() {}
NetMode netMode() { return NetMode::Off; }
bool pcConnected() { return false; }
UsbWatch usbWatch() { return UsbWatch::Wake; }
void uiMessageAlert() {}
void uiPlainText(char *dst, size_t, const char *) { dst[0] = 0; }

static int truePercent() { return (int)lroundf(soc); }

static void run(const char *what, uint32_t seconds, uint32_t every) {
  for (uint32_t t = 1; t <= seconds * 2; t++) {
    now += 500;
    step(0.5f);
    powerService();
    if (t == 1 || t % (every * 2) == 0) {
      const BatteryInfo &b = battery();
      printf("%-12s %5us  real %3d%% (ocv %.3f, %4.0f mA)  shown %3d%%  %-10s vsys %.3f cell %.3f CE %d %s\n", what,
             t / 2, truePercent(), ocv, current * 1000, b.percent, chargeStateName(b.state), b.vsys, b.cell, ce,
             lastToast);
      lastToast = "";
    }
  }
}

int main(int argc, char **argv) {
  settingsReset();
  char mode = argc > 1 ? argv[1][0] : 'n';
  settings.chargeLimit = mode == 'c';
  if (argc > 2) reg = atof(argv[2]);
  if (argc > 3) R = atof(argv[3]);
  if (argc > 4) capAs = atof(argv[4]) * 3.6f;
  ocv = ocvOf(soc);
  powerKeepAwake(true);
  powerBegin();
  run("battery", 20, 10);
  if (mode == 'g') {
    glitch = 1;
    run("1 glitch", 20, 2);
    glitch = 2;
    run("2 glitches", 20, 2);
    return 0;
  }
  plugged = true;
  run("plugged", 30, 5);
  run("charging", mode == 'c' ? 3600 : 12000, 300);
  plugged = false;
  pinStuck = mode == 's';
  run("unplugged", 120, 15);
  return 0;
}
