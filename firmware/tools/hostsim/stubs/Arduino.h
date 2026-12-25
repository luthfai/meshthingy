// Host stub of the bits of Arduino-ESP32 the UI code uses.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using std::isnan;
using std::max;
using std::min;

#define PI 3.1415926535897932384626433832795
#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define RISING 1
#define IRAM_ATTR
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))

// No-op spinlock (the phone module uses portMUX on the chip)
typedef struct {
  int dummy;
} portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))

enum esp_reset_reason_t {
  ESP_RST_UNKNOWN = 0, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_SW_DDOUBLE,
  ESP_RST_PIN, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP,
  ESP_RST_BROWNOUT, ESP_RST_SDIO
};
esp_reset_reason_t esp_reset_reason();

uint32_t millis();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void digitalWrite(int pin, int v);
int digitalRead(int pin);
void pinMode(int pin, int mode);
void tone(int pin, unsigned hz);
void noTone(int pin);
long random(long lo, long hi);
float temperatureRead();
uint32_t esp_random();
inline long map(long x, long in_min, long in_max, long out_min, long out_max) {
  return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

// Just enough of Arduino's String for Preferences::getString()
#include <string>
class String {
 public:
  String(const char *s = "") : s_(s) {}
  size_t length() const { return s_.size(); }
  const char *c_str() const { return s_.c_str(); }

 private:
  std::string s_;
};

struct SerialStub {
  // For the tests that check the boot output (function-local: no linkage fuss)
  static std::string &log() {
    static std::string s;
    return s;
  }
  void begin(int) {}
  void printf(const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log() += buf;
  }
  void println(const char *s = "") { log() += s; log() += "\n"; }
  void print(const char *s) { log() += s; }
  void flush() {}
};
extern SerialStub Serial;

struct EspStub {
  const char *getChipModel() { return "ESP32-S3"; }
  uint8_t getChipRevision() { return 0; }
  uint8_t getChipCores() { return 2; }
  uint32_t getCpuFreqMHz() { return 240; }
  uint32_t getFlashChipSize() { return 16u << 20; }
  uint32_t getPsramSize() { return 8u << 20; }
  uint32_t getFreeHeap() { return 287 * 1024; }
  uint32_t getMinFreeHeap() { return 250 * 1024; }
  uint32_t getFreePsram() { return 8100 * 1024; }
  uint32_t getSketchSize() { return 1213 * 1024; }
};
extern EspStub ESP;
