// Screen orientation: landscape (128 x 64) or portrait (64 x 128, the board
// held 90 degrees clockwise, lever on the right). Settings > Rotation picks
// landscape, portrait or auto. Auto reads gravity from the LIS3DSH (an
// accelerometer is all orientation needs) while a portrait-capable screen is
// open, with hysteresis so it doesn't flicker:
//   - the angle of gravity in the screen's plane: 0 = upright landscape,
//     90 = turned clockwise;
//   - portrait past 55 degrees, landscape again under 35;
//   - lying flat (< 0.5 g in the plane), upside down or turned the other way:
//     stays as it is;
//   - a new orientation must hold for 0.4 s, except on the first look after a
//     pause (screen off, a landscape-only app), which takes it straight away.
#include <Arduino.h>
#include <math.h>
#include "display.h"
#include "pins.h"
#include "sensors.h"
#include "settings.h"

namespace {

constexpr uint32_t POLL_MS = 100;
constexpr uint32_t FRESH_MS = 1000;  // a gap this long since the last look = start over
constexpr int STEADY_POLLS = 4;
constexpr float MIN_G = 0.5f;
constexpr float TO_PORTRAIT_DEG = 55, TO_LANDSCAPE_DEG = 35, KEEP_PAST_DEG = 150;

bool allowed = false;  // the screen on show has a portrait layout
bool autoPortrait = false;
bool portraitNow = false;
uint32_t lastPoll = 0;
int8_t candidate = -1;
int streak = 0;

void apply() {
  bool want = allowed && (settings.orientation == ORIENT_PORTRAIT ||
                          (settings.orientation == ORIENT_AUTO && autoPortrait));
  if (want == portraitNow) return;
  portraitNow = want;
  // R3 draws 90 degrees anticlockwise on the panel, which turns clockwise
  // with the board. Flip screen (the controller's 180 degrees) composes with it.
  oled.setDisplayRotation(want ? U8G2_R3 : U8G2_R0);
}

// 1 portrait, 0 landscape, -1 no clear answer (keep the current one)
int classify(float ax, float ay, float az) {
  float gx = GRAVITY_SCREEN_X(ax, ay, az), gy = GRAVITY_SCREEN_Y(ax, ay, az);
  if (settings.flip) {  // the picture is upside down on the panel: so is "down"
    gx = -gx;
    gy = -gy;
  }
  if (gx * gx + gy * gy < MIN_G * MIN_G) return -1;
  float deg = atan2f(gx, gy) * 57.2958f;
  if (deg >= TO_PORTRAIT_DEG && deg <= KEEP_PAST_DEG) return 1;
  if (deg <= TO_LANDSCAPE_DEG && deg >= -90) return 0;
  return -1;
}

}  // namespace

bool displayAllowPortrait(bool allow) {
  bool prev = allowed;
  allowed = allow;
  apply();
  return prev;
}

bool displayPortrait() { return portraitNow; }

void displayApplyOrientation() { apply(); }

void displayOrientService() {
  if (settings.orientation != ORIENT_AUTO || !allowed) return;
  uint32_t now = millis();
  if (lastPoll && now - lastPoll < POLL_MS) return;
  bool fresh = !lastPoll || now - lastPoll > FRESH_MS;
  lastPoll = now;
  float x, y, z;
  if (!accelReadG(x, y, z)) return;
  int c = classify(x, y, z);
  if (c < 0 || c == (int)autoPortrait) {
    streak = 0;
    return;
  }
  if (c != candidate) {
    candidate = c;
    streak = 0;
  }
  if (fresh || ++streak >= STEADY_POLLS) {
    autoPortrait = c == 1;
    streak = 0;
    apply();
  }
}
