// System info: device, power, live sensor values, peripherals and memory.
//
// Lever: CW / CCW = page, hold = back.
#include <Arduino.h>
#include "apps.h"
#include "display.h"
#include "hw.h"
#include "input.h"
#include "pins.h"
#include "power.h"
#include "radio.h"
#include "sensors.h"

namespace {

enum Page { DEVICE, POWER, SLEEP, SENSORS, PERIPHERALS, MEMORY, PAGES };
const char *const TITLES[] = {"Device", "Power", "Sleep", "Sensors", "Peripherals", "Memory"};

// Five lines of small text under the header (wrapped in portrait)
void lines(const char *const *text, int count) { uiLines(text, count, uiTop() + 8, uiH() - 7); }

const char *bootName() {
  switch (hwBootMode()) {
    case BootMode::Usb: return "USB plug-in";
    case BootMode::Restart: return "restart";
    default: return "lever";
  }
}

void drawPage(int page) {
  char l[5][32];
  const char *text[5] = {l[0], l[1], l[2], l[3], l[4]};
  int n = 5;
  switch (page) {
    case DEVICE:
      snprintf(l[0], 32, "%s rev %d, %d cores", ESP.getChipModel(), ESP.getChipRevision(), ESP.getChipCores());
      snprintf(l[1], 32, "CPU %lu MHz", ESP.getCpuFreqMHz());
      snprintf(l[2], 32, "Flash %lu MB, PSRAM %lu MB", ESP.getFlashChipSize() >> 20, ESP.getPsramSize() >> 20);
      snprintf(l[3], 32, "Built %s", __DATE__);
      snprintf(l[4], 32, "Booted by %s", bootName());
      break;
    case POWER: {
      const BatteryInfo &b = battery();
      uint32_t s = millis() / 1000;
      snprintf(l[0], 32, "%s, %d%%", chargeStateName(b.state), b.percent);
      snprintf(l[1], 32, "Cell ~%.2f V  out %.2f V", b.cell, b.vsys);
#if USB_SENSE
      int mv = usbPinMillivolts();
      if (mv >= 0) {
        snprintf(l[2], 32, "USB %s, IO17 at %.2f V", b.usb ? "yes" : "no", mv / 1000.0f);
      } else {  // WiFi holds ADC2
        snprintf(l[2], 32, "USB %s, IO17 %s", b.usb ? "yes" : "no", digitalRead(PIN_USB_PRESENT) ? "high" : "low");
      }
#else
      snprintf(l[2], 32, "USB not sensed%s", pcConnected() ? ", PC on" : "");
#endif
      snprintf(l[3], 32, "Charging %s", chargeEnabled() ? "allowed" : "paused");
      snprintf(l[4], 32, "Up %lu:%02lu:%02lu, %lu wakes", s / 3600, s / 60 % 60, s % 60, powerStats().wakes);
      break;
    }
    case SLEEP: {  // is the board really sleeping between packets?
      const PowerStats &p = powerStats();
      const char *blocker = sleepBlocker();
      snprintf(l[0], 32, "CPU %lu MHz", ESP.getCpuFreqMHz());
      uint32_t up = millis();
      snprintf(l[1], 32, "Slept %lu%%  since boot", (uint32_t)(p.lightSleepMs * 100ULL / (up ? up : 1)));
      snprintf(l[2], 32, "Packet wakes  %lu", p.packetWakes);
      snprintf(l[3], 32, "Timer wakes  %lu", p.timerWakes);
      if (blocker) snprintf(l[4], 32, "No sleep:  %s", blocker);
      else snprintf(l[4], 32, "Screen wakes  %lu", p.wakes);
      break;
    }
    case SENSORS: {
      const Readings &r = sensorsRead();
      if (r.bmeOk) {
        snprintf(l[0], 32, "%.2f C  %.1f %%", r.tempC, r.humidity);
        snprintf(l[1], 32, "%.2f hPa", r.pressureHpa);
      } else {
        snprintf(l[0], 32, "BME280 --");
        l[1][0] = 0;
      }
      if (r.accelOk) {
        snprintf(l[2], 32, "%+.2f %+.2f %+.2f g", r.ax, r.ay, r.az);
      } else {
        snprintf(l[2], 32, "LIS3DSH --");
      }
      snprintf(l[3], 32, "INT1 %d", r.accelInt);
      snprintf(l[4], 32, "GPS %lu ch, %lu sats", r.gpsChars, r.gpsSats);
      break;
    }
    case PERIPHERALS: {
      const Readings &r = sensorsRead();
      snprintf(l[0], 32, "OLED      %s", displayOk() ? "OK" : "--");
      snprintf(l[1], 32, "BME280    %s", r.bmeOk ? "OK" : "--");
      snprintf(l[2], 32, "LIS3DSH   %s", r.accelOk ? "OK" : "--");
      snprintf(l[3], 32, "GPS       %s", !r.gpsOn ? "off" : r.gpsChars ? "OK" : "no data");
      snprintf(l[4], 32, "LoRa %s", radioVersion());
      break;
    }
    case MEMORY:
      snprintf(l[0], 32, "Heap %lu K free", ESP.getFreeHeap() / 1024);
      snprintf(l[1], 32, "Heap low %lu K", ESP.getMinFreeHeap() / 1024);
      snprintf(l[2], 32, "PSRAM %lu K free", ESP.getFreePsram() / 1024);
      snprintf(l[3], 32, "Sketch %lu K", ESP.getSketchSize() / 1024);
      snprintf(l[4], 32, "Chip %.0f C", temperatureRead());
      break;
  }
  lines(text, n);
}

}  // namespace

void appSystem() {
  int page = DEVICE;
  uint32_t last = 0;
  bool redraw = true, drawnTall = false;
  while (true) {
    switch (inputPoll()) {
      case Event::Back:
        return;
      case Event::Down:
        page = (page + 1) % PAGES;
        uiClick();
        redraw = true;
        break;
      case Event::Up:
        page = (page + PAGES - 1) % PAGES;
        uiClick();
        redraw = true;
        break;
      default:
        break;
    }
    uint32_t period = page == SENSORS ? 200 : 1000;
    if (redraw || millis() - last >= period || uiPortrait() != drawnTall) {
      redraw = false;
      drawnTall = uiPortrait();
      last = millis();
      oled.clearBuffer();
      uiHeader(TITLES[page]);
      drawPage(page);
      uiDots(uiH() - 1, PAGES, page);
      uiSend();
    }
    delay(10);
  }
}
