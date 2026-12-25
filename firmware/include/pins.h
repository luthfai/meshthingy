#pragma once

// meshthingy rev R1 pin map — see the "Pin map" table in the top-level README.

// Power
#define PIN_POWER_HOLD    9   // SYS_EN via Q3: drive HIGH to keep the buck enabled
#define PIN_USB_PRESENT   17  // BQ24072 PGOOD via D3, active low

// How IO17 (PGOOD) is read. Override with -DUSB_SENSE=n in platformio.ini.
//   0  not at all: USB is never detected ("Charging" never shows, the battery
//      % reads high while plugged in). For R1 boards with D4 fitted backwards
//      that use WiFi: mode 2 needs ADC2, which WiFi takes over. Charging itself
//      still works, the charger doesn't need the MCU.
//   1  digital input: boards with D4 the right way round. Works with WiFi.
//   2  through ADC2: R1 boards with D4 backwards (IO17 sits at ~0.95 V without
//      USB). Readings stall while WiFi is on.
#ifndef USB_SENSE
#define USB_SENSE 1
#endif
#define PIN_CHARGE_EN     18  // BQ24072 CE, low = charging allowed (R7 pull-down)
#define PIN_BATT_SENSE    8   // ADC1_CH7, reads VSYS / 2
// VSYS = IO8 reading x 2 x this. Calibrated on the first R1 board
// (2026-12-07, on battery): the screen read 3.81 V with 3.87 V measured at the
// cell, i.e. ADC + divider tolerance read 1.6 % low. Another board needs its
// own: measure the cell on battery, compare with System > Power "out".
#ifndef BATT_SENSE_GAIN
#define BATT_SENSE_GAIN   1.0157f
#endif
// The cell and the charger, for the gauge's end-of-charge model (power.cpp).
// Capacity: of the cell you fit, in mAh. Charge current: R4 1k on ISET, KISET 890 A-ohm.
// Resistance: the cell's terminal voltage rise per amp of charge current, at
// J2; measured 0.31 V at 0.89 A on 2026-12-07 (the gauge relearns it at each
// plug-in made at constant current).
#ifndef BATT_CAPACITY_MAH
#define BATT_CAPACITY_MAH 1500
#endif
#define CHARGE_CURRENT_MA 890
#define BATT_R_OHM        0.35f

// Lever switch (U5), all active low
#define PIN_LEVER_PUSH    10
#define PIN_LEVER_CCW     11
#define PIN_LEVER_CW      12

// Outputs
#define PIN_BUZZER        16  // Q1 gate, magnetic transducer, needs a PWM tone
#define PIN_VIB_MOTOR     15  // Q4 gate
#define PIN_STATUS_LED    21  // D2 via R22

// Flip to 0 if D2 turns out to be wired from +3V3 into the pin.
#define LED_ACTIVE_HIGH   1

// Shared I2C bus: OLED (0x3C), BME280 (0x76), LIS3DSH (0x1D)
#define PIN_I2C_SDA       13
#define PIN_I2C_SCL       14
#define PIN_ACCEL_INT     48  // LIS3DSH INT1

// The OLED gets a faster bus than the sensors (LIS3DSH tops out at 400 kHz).
// Drop OLED_I2C_HZ to 400000 if the picture glitches.
#define OLED_I2C_HZ       800000
#define SENSOR_I2C_HZ     400000

// Gravity in screen coordinates (x right, y down) from the LIS3DSH axes, in g.
// If the fluid runs the wrong way, flip the sign or swap ax / ay here.
#define GRAVITY_SCREEN_X(ax, ay, az) (-(ax))
#define GRAVITY_SCREEN_Y(ax, ay, az) (ay)

// GNSS (U2 · ATGM336H)
#define PIN_GPS_RX        42  // MCU RX <- GPS TXD
#define PIN_GPS_TX        41  // MCU TX -> GPS RXD
#define PIN_GPS_PPS       40
#define PIN_GPS_RESET     38  // nRESET, active low
#define PIN_GPS_EN        39  // ON/OFF, high = on

// LoRa (U4 · HT-RA62 / SX1262). Only probed and put to sleep for now (radio.cpp).
#define PIN_LORA_SCK      43  // TXD0 on the module, free since Serial is native USB
#define PIN_LORA_MOSI     1
#define PIN_LORA_MISO     2
#define PIN_LORA_CS       6
#define PIN_LORA_BUSY     44  // RXD0
#define PIN_LORA_DIO1     4
#define PIN_LORA_RESET    5
