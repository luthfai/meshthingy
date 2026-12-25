#pragma once
typedef int gpio_num_t;
enum { GPIO_INTR_LOW_LEVEL, GPIO_INTR_HIGH_LEVEL };
inline int gpio_wakeup_enable(gpio_num_t, int) { return 0; }
inline int gpio_wakeup_disable(gpio_num_t) { return 0; }
inline int gpio_hold_en(gpio_num_t) { return 0; }
inline int gpio_hold_dis(gpio_num_t) { return 0; }
inline int gpio_pullup_en(gpio_num_t) { return 0; }
inline int gpio_pullup_dis(gpio_num_t) { return 0; }
