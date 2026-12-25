#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "pins.h"
#include "display.h"
#include "settings.h"

static const uint8_t OLED_ADDR = 0x3C;

// Most 0.96" modules are SSD1306. If the picture is shifted by two pixels with
// garbage down one edge, it's an SH1106: swap this for
// U8G2_SH1106_128X64_NONAME_F_HW_I2C.
// Don't pass clock/data pins here: U8g2 would pinMode() them as plain outputs,
// cutting them off from the I2C peripheral and hanging the bus. Instead Wire is
// started on our pins first, and U8g2's own Wire.begin() then leaves it alone
// (without that it would pick the ESP32-S3 defaults, and IO9 is the power hold).
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
static bool oledOk = false;

bool displayBegin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);  // no-op if sensorsBegin() already did it

  Wire.beginTransmission(OLED_ADDR);
  if (Wire.endTransmission() != 0) {
    Serial.println("OLED:    no response at 0x3C");
    return false;
  }
  oled.setI2CAddress(OLED_ADDR << 1);
  oled.setBusClock(OLED_I2C_HZ);
  oledOk = oled.begin();
  displayApplyFlip();
  oled.setContrast(BRIGHTNESS[settings.brightness]);
  oled.setFontMode(1);  // transparent: text can go over graphics, and XOR (draw color 2) works
  oled.setFont(u8g2_font_6x10_tf);
  Serial.printf("OLED:    %s\n", oledOk ? "OK" : "init failed");
  return oledOk;
}

bool displayOk() { return oledOk; }

void displayApplyFlip() { oled.setFlipMode(settings.flip ? 1 : 0); }
