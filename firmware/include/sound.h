#pragma once

#include <stdint.h>

// Melodies on the buzzer, in the background: an esp_timer steps through the
// notes, so screens keep running (and polling the lever) while it plays. At
// the Settings volume, through buzzerTone(). A plain beep() stops a melody
// (alarms and power-off sounds win); key clicks are skipped while one plays.

struct Note {
  uint16_t hz;  // 0 = rest
  uint16_t ms;
};

void soundPlay(const Note *notes, int count, bool loop = false);  // notes must outlive the playing
bool soundPlayRtttl(const char *rtttl, bool loop = false);       // false if it doesn't parse
void soundStop();
bool soundPlaying();

// RTTTL ("name:d=4,o=5,b=120:8c6,p,4e.") into notes; returns how many (0 = bad).
// Octave 4 holds A440.
int rtttlParse(const char *rtttl, Note *out, int cap);

// Settings > Message sound
enum MsgSound : uint8_t { MSG_CLASSIC, MSG_MESHTASTIC, MSG_MORSE, MSG_DING, MSG_MOZART, MSG_VIBRATE, MSG_SOUND_COUNT };
extern const char *const MSG_SOUND_NAMES[MSG_SOUND_COUNT];
void soundMessage(uint8_t which);  // plays it (nothing for Vibrate)

extern const char RTTTL_HAPPY_BIRTHDAY[];
