#pragma once

// Lever switch U5 as UI events:
//   CW = Down, CCW = Up (auto-repeat while held)
//   short push = Select, push held 0.6 s = Back
//   push held 3 s = power off
//
// inputPoll() also runs powerService(), so any screen that polls the lever gets
// GPS parsing, the battery gauge and sleep-on-idle for free.

enum class Event { None, Up, Down, Select, Back };

struct LeverState {
  bool push, cw, ccw;
};

void inputBegin();
Event inputPoll();
LeverState inputRaw();                  // debounced positions, for games
void inputIgnoreUntilReleased();        // e.g. the push that woke the screen
