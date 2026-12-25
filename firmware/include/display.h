#pragma once

#include <U8g2lib.h>

// 0.96" I2C OLED (U1) at 0x3C, sharing the sensor bus.

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled;

bool displayBegin();
bool displayOk();
void displayApplyFlip();  // Settings > Flip screen

// Orientation (src/orient.cpp). Portrait is 64 x 128: the board held 90
// degrees clockwise, lever on the right. Only screens with a portrait layout
// turn: the launcher allows it per app, and full-screen interruptions (alarm,
// charging, power off) hold landscape with DisplayLandscape. Layouts read the
// size from oled.getDisplayWidth() / getDisplayHeight() (uiW() / uiH()).
bool displayAllowPortrait(bool allow);  // returns the previous value
bool displayPortrait();                 // drawing in portrait now
void displayApplyOrientation();         // after Settings > Rotation / Flip changes
void displayOrientService();            // from powerService(): Auto reads the accelerometer

struct DisplayLandscape {  // landscape for this scope
  bool prev;
  DisplayLandscape() : prev(displayAllowPortrait(false)) {}
  ~DisplayLandscape() { displayAllowPortrait(prev); }
};
