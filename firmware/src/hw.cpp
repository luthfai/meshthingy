#include <Arduino.h>
#include <driver/adc.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_adc_cal.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <HWCDC.h>
#include "hw.h"
#include "pins.h"
#include "settings.h"
#include "sound.h"

static BootMode bootMode = BootMode::Lever;
static bool charging = true;

// Outputs held at their level through deep sleep. IO9 keeps the power on; the
// /GPS_EN net has no pull, so a floating IO39 could leave the GPS running.
// IO39 is a digital pad (not RTC), which also needs gpio_deep_sleep_hold_en().
static const gpio_num_t SLEEP_HELD[] = {
    (gpio_num_t)PIN_POWER_HOLD, (gpio_num_t)PIN_GPS_EN,   (gpio_num_t)PIN_LORA_CS,
    (gpio_num_t)PIN_LORA_RESET, (gpio_num_t)PIN_CHARGE_EN, (gpio_num_t)PIN_BUZZER,
    (gpio_num_t)PIN_VIB_MOTOR,  (gpio_num_t)PIN_STATUS_LED,
};

void hwClearWakeInterrupts() {
  const gpio_num_t pins[] = {(gpio_num_t)PIN_LEVER_PUSH, (gpio_num_t)PIN_LEVER_CW,  (gpio_num_t)PIN_LEVER_CCW,
                             (gpio_num_t)PIN_USB_PRESENT, (gpio_num_t)PIN_ACCEL_INT, (gpio_num_t)PIN_LORA_DIO1};
  for (gpio_num_t p : pins) {
    gpio_intr_disable(p);
    gpio_set_intr_type(p, GPIO_INTR_DISABLE);
  }
}

void hwBegin() {
  // Must happen before anything slow, or the board turns off when the lever is
  // released. The level is set before releasing a hold left by restartToLauncher().
  pinMode(PIN_POWER_HOLD, OUTPUT);
  digitalWrite(PIN_POWER_HOLD, HIGH);
  gpio_hold_dis((gpio_num_t)PIN_POWER_HOLD);

  // The light-sleep wake pins may still carry a level interrupt from before a
  // panic or software reset (the GPIO block isn't reset with the CPU). Arduino's
  // pinMode() keeps a pin's interrupt type and enables it, and the first
  // attachInterrupt() (GPS PPS) starts the ISR service: a pin sitting at its
  // level then interrupts nonstop (interrupt watchdog, boot loop). Clear them.
  hwClearWakeInterrupts();

  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  pinMode(PIN_VIB_MOTOR, OUTPUT);
  digitalWrite(PIN_VIB_MOTOR, LOW);
  pinMode(PIN_STATUS_LED, OUTPUT);
  setLed(false);

  pinMode(PIN_CHARGE_EN, OUTPUT);
  chargeEnable(true);
  // hwDeepSleep() made these two RTC inputs for the wake: back to digital.
  rtc_gpio_deinit((gpio_num_t)PIN_USB_PRESENT);
  rtc_gpio_deinit((gpio_num_t)PIN_LEVER_PUSH);
  // Not sensed: no pull-up, which would only feed the D3 / D4 leak (~50 uA).
  pinMode(PIN_USB_PRESENT, USB_SENSE ? INPUT_PULLUP : INPUT);
  pinMode(PIN_LEVER_PUSH, INPUT_PULLUP);

  // Keep the LoRa module deselected and out of reset so it isn't fighting anything.
  pinMode(PIN_LORA_CS, OUTPUT);
  digitalWrite(PIN_LORA_CS, HIGH);
  pinMode(PIN_LORA_RESET, OUTPUT);
  digitalWrite(PIN_LORA_RESET, HIGH);
  pinMode(PIN_GPS_EN, OUTPUT);
  digitalWrite(PIN_GPS_EN, LOW);  // sensorsBegin() switches it on

  // Pad holds survive deep sleep and resets (only a power-up clears them), so
  // release what hwSleepHold() set, now that each pin is at its boot level.
  gpio_deep_sleep_hold_dis();
  for (gpio_num_t p : SLEEP_HELD) gpio_hold_dis(p);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_BATT_SENSE, ADC_11db);

  // Only a real power-up can be a USB plug-in: the latch's other sources are
  // the lever (still held now) and our own hold across a software reset.
  delayMicroseconds(100);  // let the pull-ups settle
  esp_reset_reason_t why = esp_reset_reason();
  bool powerUp = why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT || why == ESP_RST_UNKNOWN;
  if (!powerUp) {
    bootMode = BootMode::Restart;
  } else if (digitalRead(PIN_LEVER_PUSH) == HIGH && usbPresent()) {
    bootMode = BootMode::Usb;
  } else {
    bootMode = BootMode::Lever;
  }
}

BootMode hwBootMode() { return bootMode; }

void powerHold(bool on) { digitalWrite(PIN_POWER_HOLD, on ? HIGH : LOW); }

void chargeEnable(bool on) {
  charging = on;
  digitalWrite(PIN_CHARGE_EN, on ? LOW : HIGH);
}

bool chargeEnabled() { return charging; }

void cpuFast(bool fast) {
  uint32_t mhz = fast ? 240 : 80;
  if (getCpuFrequencyMhz() != mhz) setCpuFrequencyMhz(mhz);
}

void setLed(bool on) {
  digitalWrite(PIN_STATUS_LED, (on == LED_ACTIVE_HIGH) ? HIGH : LOW);
}

// Q1 switches the transducer from 3.3 V, so the PWM duty sets how hard each
// cycle drives it: that is the volume. (tone() always plays at 50 %, the loudest,
// and uses LEDC channel 0; don't mix the two.)
static const uint8_t BUZZER_CH = 7;
static const uint8_t BUZZER_BITS = 10;  // duty out of 1024
static bool buzzing = false;

void buzzerTone(uint32_t hz) {
  if (!hz) {
    if (!buzzing) return;
    ledcWrite(BUZZER_CH, 0);
    ledcDetachPin(PIN_BUZZER);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);  // leave Q1 off, not sitting half-on
    buzzing = false;
    return;
  }
  ledcSetup(BUZZER_CH, hz, BUZZER_BITS);
  if (!buzzing) ledcAttachPin(PIN_BUZZER, BUZZER_CH);
  ledcWrite(BUZZER_CH, VOLUME_DUTY[settings.volume - 1]);
  buzzing = true;
}

void beep(uint32_t hz, uint32_t ms) {
  soundStop();  // a plain beep (alarm, power off, volume sample) wins over a melody
  buzzerTone(hz);
  delay(ms);
  buzzerTone(0);
}

void vibrate(uint32_t ms) {
  digitalWrite(PIN_VIB_MOTOR, HIGH);
  delay(ms);
  digitalWrite(PIN_VIB_MOTOR, LOW);
}

// IO17 reads PGOOD through D3; USB_SENSE (pins.h) says how. On R1 with D4 fitted
// backwards, the pull-up's current runs on through D4 into Q3 while the hold is
// on, leaving IO17 at ~0.95 V with USB out, which the digital input takes for
// low. With USB in it is D3's drop, ~0.48 V. Mode 2 tells the two apart on ADC2.
constexpr int USB_PIN_THRESHOLD_MV = 720;
constexpr int USB_PIN_HIGH_MV = 2000;  // above this it's a proper logic high

bool usbPresent() {
#if USB_SENSE == 1
  return digitalRead(PIN_USB_PRESENT) == LOW;
#elif USB_SENSE == 2
  static bool last = false;
  int mv = usbPinMillivolts();
  if (mv >= 0) last = mv < USB_PIN_THRESHOLD_MV;  // -1: WiFi has ADC2, keep the last reading
  return last;
#else
  return false;
#endif
}

UsbWatch usbWatch() {
#if USB_SENSE == 1
  return UsbWatch::Wake;
#elif USB_SENSE == 2
  return usbPinMillivolts() > USB_PIN_HIGH_MV ? UsbWatch::Wake : UsbWatch::Poll;
#else
  return UsbWatch::None;
#endif
}

// Start-of-frame packets from a host, which needs no IO17 (but not a charger).
bool pcConnected() { return HWCDC::isPlugged(); }

// IO17 is also ADC2_CH6. Measured with its pull-up on, as the digital input
// sees it. analogReadMilliVolts() would switch the pull-up off first, so this
// goes to the ADC driver directly. -1 if not sensed or ADC2 is busy.
int usbPinMillivolts() {
#if USB_SENSE == 0
  return -1;
#else
  static esp_adc_cal_characteristics_t cal;
  static bool calibrated = false;
  if (!calibrated) {
    esp_adc_cal_characterize(ADC_UNIT_2, ADC_ATTEN_DB_12, ADC_WIDTH_BIT_12, 1100, &cal);
    calibrated = true;
  }
  adc2_config_channel_atten(ADC2_CHANNEL_6, ADC_ATTEN_DB_12);  // hands the pad to the RTC side
  rtc_gpio_pullup_en((gpio_num_t)PIN_USB_PRESENT);
  delayMicroseconds(50);
  int raw = 0;
  esp_err_t err = adc2_get_raw(ADC2_CHANNEL_6, ADC_WIDTH_BIT_12, &raw);
  rtc_gpio_pullup_dis((gpio_num_t)PIN_USB_PRESENT);
  pinMode(PIN_USB_PRESENT, INPUT_PULLUP);  // back to a digital input
  return err == ESP_OK ? (int)esp_adc_cal_raw_to_voltage(raw, &cal) : -1;
#endif
}

float batteryVolts() {
  return analogReadMilliVolts(PIN_BATT_SENSE) * 2 * BATT_SENSE_GAIN / 1000.0f;
}

void hwDeepSleep(uint32_t ms, bool usbWake) {
  powerHold(true);
  digitalWrite(PIN_GPS_EN, LOW);
  digitalWrite(PIN_LORA_CS, HIGH);
  digitalWrite(PIN_LORA_RESET, HIGH);
  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_VIB_MOTOR, LOW);
  setLed(false);
  for (gpio_num_t p : SLEEP_HELD) gpio_hold_en(p);
  gpio_deep_sleep_hold_en();

  // Wake on the lever push (IO10, low) and, unless USB is already in, on a USB
  // plug-in (IO17 = PGOOD, low). Neither has an external pull-up, so the RTC
  // pull-ups stay on through the sleep (RTC peripherals powered).
  uint64_t mask = 1ULL << PIN_LEVER_PUSH;
#if USB_SENSE == 1
  if (usbWake) mask |= 1ULL << PIN_USB_PRESENT;
#endif
  for (int pin : {PIN_LEVER_PUSH, PIN_USB_PRESENT}) {
    if (!(mask & (1ULL << pin))) continue;
    rtc_gpio_init((gpio_num_t)pin);
    rtc_gpio_set_direction((gpio_num_t)pin, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pulldown_dis((gpio_num_t)pin);
    rtc_gpio_pullup_en((gpio_num_t)pin);
  }
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
  esp_deep_sleep_start();
}

void restartToLauncher() {
  digitalWrite(PIN_POWER_HOLD, HIGH);
  gpio_hold_en((gpio_num_t)PIN_POWER_HOLD);
  Serial.flush();
  ESP.restart();
}
