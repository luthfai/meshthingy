#include <Arduino.h>
#include "display.h"
#include "hw.h"
#include "input.h"
#include "pins.h"
#include "power.h"
#include "settings.h"

static const uint32_t DEBOUNCE_MS     = 30;
static const uint32_t BACK_MS         = 600;
static const uint32_t POWER_OFF_MS    = 3000;
static const uint32_t REPEAT_DELAY_MS = 400;
static const uint32_t REPEAT_MS       = 120;

// Debounced active-low input.
struct Button {
  uint8_t pin;
  bool pressed = false;
  bool lastRaw = false;
  uint32_t changedAt = 0;
  uint32_t pressedAt = 0;

  explicit Button(uint8_t p) : pin(p) {}

  void begin() {
    pinMode(pin, INPUT_PULLUP);
    lastRaw = pressed = digitalRead(pin) == LOW;
    pressedAt = millis();
  }

  // Returns true once on each new press.
  bool update() {
    bool raw = digitalRead(pin) == LOW;
    uint32_t now = millis();
    if (raw != lastRaw) {
      lastRaw = raw;
      changedAt = now;
    }
    if (raw != pressed && now - changedAt >= DEBOUNCE_MS) {
      pressed = raw;
      if (pressed) {
        pressedAt = now;
        return true;
      }
    }
    return false;
  }

  uint32_t heldFor() const { return pressed ? millis() - pressedAt : 0; }
};

static Button push(PIN_LEVER_PUSH);
static Button cw(PIN_LEVER_CW);
static Button ccw(PIN_LEVER_CCW);

// The push is usually still held from switching on; ignore it until released.
static bool pushArmed = false;
static bool turnArmed = true;
static bool backSent = false;
static uint32_t nextRepeat = 0;

void inputBegin() {
  push.begin();
  cw.begin();
  ccw.begin();
  pushArmed = !push.pressed;
}

void inputIgnoreUntilReleased() {
  pushArmed = false;
  turnArmed = false;
}

LeverState inputRaw() {
  push.update();
  cw.update();
  ccw.update();
  return {push.pressed && pushArmed, cw.pressed, ccw.pressed};
}

static Event poll() {
  uint32_t now = millis();
  bool pushNew = push.update();
  bool cwNew = cw.update();
  bool ccwNew = ccw.update();

  if (!turnArmed) {
    if (!cw.pressed && !ccw.pressed) turnArmed = true;
    return Event::None;
  }

  if (!pushArmed) {
    if (!push.pressed) pushArmed = true;
    pushNew = false;
  } else {
    if (pushNew) backSent = false;
    if (push.pressed && push.heldFor() >= POWER_OFF_MS) {
      powerOff();
      pushArmed = false;  // still held after a refused power-off
      return Event::None;
    }
    if (push.pressed && !backSent && push.heldFor() >= BACK_MS) {
      backSent = true;
      return Event::Back;
    }
    // Select fires on release, so a long press doesn't also select.
    static bool wasPressed = false;
    bool released = wasPressed && !push.pressed;
    wasPressed = push.pressed;
    if (released && !backSent) return Event::Select;
  }

  if (cwNew || ccwNew) {
    nextRepeat = now + REPEAT_DELAY_MS;
    return cwNew ? Event::Down : Event::Up;
  }
  if ((cw.pressed || ccw.pressed) && (int32_t)(now - nextRepeat) >= 0) {
    nextRepeat = now + REPEAT_MS;
    return cw.pressed ? Event::Down : Event::Up;
  }
  return Event::None;
}

Event inputPoll() {
  powerService();
  Event e = poll();
  // Settings > Portrait lever: in portrait the lever points sideways, and
  // which way feels like "down" depends on the hand.
  if (settings.leverSwap && displayPortrait()) {
    if (e == Event::Up) e = Event::Down;
    else if (e == Event::Down) e = Event::Up;
  }
  if (e != Event::None || push.pressed || cw.pressed || ccw.pressed) powerActivity();
  return e;
}
