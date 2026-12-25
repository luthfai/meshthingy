#ifndef Pins_Arduino_h
#define Pins_Arduino_h

#include <stdint.h>

#define USB_VID 0x303a
#define USB_PID 0x1001

// Default Wire is the shared sensor/OLED bus. Must not fall back to the S3
// defaults (8/9): IO9 is the power hold.
static const uint8_t SDA = 13;
static const uint8_t SCL = 14;

// Default SPI is the LoRa module
static const uint8_t SS = 6;
static const uint8_t MOSI = 1;
static const uint8_t MISO = 2;
static const uint8_t SCK = 43;

static const uint8_t TX = 43;
static const uint8_t RX = 44;

static const uint8_t LED_BUILTIN = 21;
#define BUILTIN_LED LED_BUILTIN
#define LED_BUILTIN LED_BUILTIN

#endif /* Pins_Arduino_h */
