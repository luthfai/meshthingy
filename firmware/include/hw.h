#pragma once

#include <stdint.h>

// Board-level helpers: power latch, charger, buzzer, motor, LED, battery sense.

enum class BootMode {
  Lever,    // the lever's push switched the board on
  Usb,      // plugging in USB switched it on (show the charging screen)
  Restart,  // software reset, watchdog or a reset after flashing
};

void hwBegin();  // call first thing in setup(): grabs the power latch
BootMode hwBootMode();
// gpio_wakeup_disable() leaves a pin's level interrupt type set, and Arduino's
// pinMode() would then enable it: call after every light sleep (and at boot).
void hwClearWakeInterrupts();
void powerHold(bool on);     // IO9: released, the board turns off (once USB is unplugged)
void chargeEnable(bool on);  // BQ24072 CE
bool chargeEnabled();
void buzzerTone(uint32_t hz);         // at the Settings volume until called with 0
void beep(uint32_t hz, uint32_t ms);  // buzzerTone() for ms, then off
void vibrate(uint32_t ms);
void setLed(bool on);

// CPU clock: 80 MHz normally (WiFi, Bluetooth, the mesh and every screen run
// fine there; the peripheral bus stays at 80 MHz, so I2C / UART / LEDC timing
// doesn't change), 240 MHz for heavy screens. Never below 80: the bus clock
// would drop and WiFi stops. Hold a CpuFast for the length of a heavy screen.
void cpuFast(bool fast);
struct CpuFast {
  CpuFast() { cpuFast(true); }
  ~CpuFast() { cpuFast(false); }
};
bool usbPresent();  // per USB_SENSE (pins.h); always false in mode 0
// How the sleep loop can learn that USB went in: IO17 wakes the chip, it has to
// be polled, or it can't be seen at all (USB_SENSE 0).
enum class UsbWatch { None, Wake, Poll };
UsbWatch usbWatch();
bool pcConnected();  // a computer is talking to the native USB port (not a charger)
// IO17's actual voltage: ~0.5 V while PGOOD pulls it low through D3, ~3.1 V
// (the ADC's ceiling) once PGOOD lets go; ~0.95 V on R1 boards with D4
// backwards. -1 when USB_SENSE is 0 or WiFi holds ADC2.
int usbPinMillivolts();
float batteryVolts();       // VSYS; the battery voltage when running on battery
void restartToLauncher();   // software reset that keeps the power latch held
// Deep sleep for ms with every output held (the latch too), waking on the timer,
// the lever push and (usbWake) a USB plug-in. A wake is a cold boot; hwBegin()
// releases the holds. Does not return.
void hwDeepSleep(uint32_t ms, bool usbWake);

static const uint32_t BUZZER_HZ = 2700;  // around the transducer's resonance
