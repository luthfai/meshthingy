#pragma once
#include <stdint.h>
typedef int esp_sleep_wakeup_cause_t;
enum { ESP_SLEEP_WAKEUP_TIMER = 4, ESP_SLEEP_WAKEUP_GPIO = 7, ESP_SLEEP_WAKEUP_ALL = 0 };
inline int esp_sleep_enable_gpio_wakeup() { return 0; }
inline int esp_sleep_enable_timer_wakeup(uint64_t) { return 0; }
inline int esp_light_sleep_start() { return 0; }
inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return 0; }
inline int esp_sleep_disable_wakeup_source(int) { return 0; }
// The test binary counts these to see the tick boots that deep-sleep.
extern int hostDeepSleeps;
inline void esp_deep_sleep(uint64_t) { hostDeepSleeps++; }
