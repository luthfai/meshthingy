// Host stand-in for U8g2's C++ wrapper: forwards to the real C library.
#pragma once
#include <cstdint>
extern "C" {
#include "u8g2.h"
}

#define U8X8_PIN_NONE 255

void simFrame(const uint8_t *buf);  // called on every sendBuffer()

class U8G2_SSD1306_128X64_NONAME_F_HW_I2C {
 public:
  u8g2_t u;
  U8G2_SSD1306_128X64_NONAME_F_HW_I2C(const u8g2_cb_t *rot, uint8_t) {
    u8g2_Setup_ssd1306_128x64_noname_f(&u, rot, u8x8_byte_empty, u8x8_dummy_cb);
  }
  bool begin() { return true; }
  void clearBuffer() { u8g2_ClearBuffer(&u); }
  void sendBuffer() { simFrame(u.tile_buf_ptr); }
  uint8_t *getBufferPtr() { return u.tile_buf_ptr; }
  void setFont(const uint8_t *f) { u8g2_SetFont(&u, f); }
  void setFontMode(uint8_t m) { u8g2_SetFontMode(&u, m); }
  void setDrawColor(uint8_t c) { u8g2_SetDrawColor(&u, c); }
  u8g2_uint_t drawStr(u8g2_uint_t x, u8g2_uint_t y, const char *s) { return u8g2_DrawStr(&u, x, y, s); }
  u8g2_uint_t getStrWidth(const char *s) { return u8g2_GetStrWidth(&u, s); }
  void drawPixel(u8g2_uint_t x, u8g2_uint_t y) { u8g2_DrawPixel(&u, x, y); }
  void drawHLine(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w) { u8g2_DrawHLine(&u, x, y, w); }
  void drawVLine(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t h) { u8g2_DrawVLine(&u, x, y, h); }
  void drawLine(u8g2_uint_t x0, u8g2_uint_t y0, u8g2_uint_t x1, u8g2_uint_t y1) { u8g2_DrawLine(&u, x0, y0, x1, y1); }
  void drawBox(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h) { u8g2_DrawBox(&u, x, y, w, h); }
  void drawFrame(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h) { u8g2_DrawFrame(&u, x, y, w, h); }
  void drawRBox(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, u8g2_uint_t r) { u8g2_DrawRBox(&u, x, y, w, h, r); }
  void drawRFrame(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, u8g2_uint_t r) { u8g2_DrawRFrame(&u, x, y, w, h, r); }
  void drawCircle(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t r, uint8_t o = U8G2_DRAW_ALL) { u8g2_DrawCircle(&u, x, y, r, o); }
  void drawDisc(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t r, uint8_t o = U8G2_DRAW_ALL) { u8g2_DrawDisc(&u, x, y, r, o); }
  void drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2) { u8g2_DrawTriangle(&u, x0, y0, x1, y1, x2, y2); }
  void setDisplayRotation(const u8g2_cb_t *r) { u8g2_SetDisplayRotation(&u, r); }
  u8g2_uint_t getDisplayWidth() { return u8g2_GetDisplayWidth(&u); }
  u8g2_uint_t getDisplayHeight() { return u8g2_GetDisplayHeight(&u); }
  void setClipWindow(u8g2_uint_t x0, u8g2_uint_t y0, u8g2_uint_t x1, u8g2_uint_t y1) { u8g2_SetClipWindow(&u, x0, y0, x1, y1); }
  void setMaxClipWindow() { u8g2_SetMaxClipWindow(&u); }
  void drawXBM(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, const uint8_t *bits) { u8g2_DrawXBM(&u, x, y, w, h, bits); }
  void setContrast(uint8_t) {}
  void setPowerSave(uint8_t) {}
  void setFlipMode(uint8_t) {}
  void setI2CAddress(uint8_t) {}
  void setBusClock(uint32_t) {}
};
