// meshthingy rev R1 — ESP32-S3-WROOM-1 + HT-RA62 (SX1262) + ATGM336H
// Pin map: see the "Pin map" table in the meshthingy README.

#define MESHTHINGY

// Power latch: IO9 must be driven high early or the board turns off when the
// lever is released. Handled in variant.cpp (initVariant / variant_shutdown).
#define MESHTHINGY_POWER_HOLD 9

// USB power: BQ24072 ~PGOOD through D3, low while USB is in. No external
// pull-up, so it uses the internal one (EXT_PWR_DETECT_ACTIVE_LOW comes from
// patches/0003). Needs D4 the right way round: with it backwards (as first
// built on R1), IO17 sits at ~0.95 V without USB and always reads low.
#define EXT_PWR_DETECT 17
#define EXT_PWR_DETECT_ACTIVE_LOW

// Display: 0.96" SSD1306 on the shared I2C bus
#define USE_SSD1306
#define I2C_SDA 13
#define I2C_SCL 14

// Status LED
#define LED_POWER 21
#define LED_STATE_ON 1

// Lever switch U5: push is the user button (also wakes from deep sleep),
// CCW / CW act as up / down. All active low, no external pull-ups.
#define BUTTON_PIN 10
#define BUTTON_NEED_PULLUP
#define INPUTDRIVER_ENCODER_TYPE 2
#define INPUTDRIVER_TWO_WAY_ROCKER
#define INPUTDRIVER_TWO_WAY_ROCKER_LEFT 11
#define INPUTDRIVER_TWO_WAY_ROCKER_RIGHT 12
#define UPDOWN_LONG_PRESS_REPEAT_INTERVAL 150

// Buzzer (magnetic transducer via Q1) and vibration motor (via Q4)
#define PIN_BUZZER 16
#define PIN_VIBRATION 15

// Battery: VSYS / 2 through R16/R17 (100k / 100k). VSYS is the charger's
// output, ~0.3 V above the cell on USB, so variant.cpp keeps its own gauge
// (hook from patches/0003).
#define VARIANT_BATTERY_PERCENT
#define BATTERY_PIN 8
#define ADC_CHANNEL ADC1_GPIO8_CHANNEL
#define ADC_MULTIPLIER 2.0

// GNSS: ATGM336H, 9600 baud factory default
#define HAS_GPS 1
#define GPS_RX_PIN 42 // MCU RX <- GPS TXD
#define GPS_TX_PIN 41 // MCU TX -> GPS RXD
#define PIN_GPS_PPS 40
#define PIN_GPS_RESET 38
#define GPS_RESET_MODE LOW // nRESET is active low
#define PIN_GPS_EN 39
#define GPS_EN_ACTIVE HIGH

// LoRa: HT-RA62 (SX1262, 1.8 V TCXO on DIO3, internal RF switch on DIO2)
#define USE_SX1262
#define LORA_SCK 43
#define LORA_MISO 2
#define LORA_MOSI 1
#define LORA_CS 6
#define LORA_RESET 5
#define LORA_DIO1 4

#define SX126X_CS LORA_CS
#define SX126X_DIO1 LORA_DIO1
#define SX126X_BUSY 44
#define SX126X_RESET LORA_RESET
#define SX126X_DIO2_AS_RF_SWITCH
#define SX126X_DIO3_TCXO_VOLTAGE 1.8
#define TCXO_OPTIONAL // also works if a crystal module (e.g. RA-01SH) is fitted
