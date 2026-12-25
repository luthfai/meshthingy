// Background melodies on the buzzer (see sound.h).
#include <Arduino.h>
#include <ctype.h>
#include <math.h>
#include "hw.h"
#include "sound.h"

const char *const MSG_SOUND_NAMES[MSG_SOUND_COUNT] = {"Classic", "Meshtastic", "Morse SMS", "Ding", "Mozart", "Vibrate"};

// Stock Meshtastic's default external-notification ringtone (userPrefs.jsonc,
// USERPREFS_RINGTONE_RTTTL in firmware 2.7): a fast double trill.
static const char RTTTL_MESHTASTIC[] =
    "24:d=32,o=5,b=565:f6,p,f6,4p,p,f6,p,f6,2p,p,b6,p,b6,p,b6,p,b6,p,b,p,b,p,b,p,b,p,b,p,b,p,b,p,b,1p.,2p.,p";
// "SMS" in Morse: ... -- ...
static const char RTTTL_MORSE[] = "sms:d=16,o=7,b=150:e,p,e,p,e,8p.,8e.,p,8e.,8p.,e,p,e,p,e";
static const char RTTTL_DING[] = "ding:d=4,o=7,b=160:8e,2c";
// The opening of Mozart's Symphony No. 40
static const char RTTTL_MOZART[] = "mozart:d=8,o=6,b=200:d#,d,4d,d#,d,4d,d#,d,4d,4a#";
const char RTTTL_HAPPY_BIRTHDAY[] =
    "bday:d=4,o=6,b=140:8g.,16g,a,g,c7,2b,8g.,16g,a,g,d7,2c7,8g.,16g,g7,e7,c7,b,a,8f7.,16f7,e7,c7,d7,2c7";

int rtttlParse(const char *s, Note *out, int cap) {
  const char *p = strchr(s, ':');
  if (!p) return 0;
  p++;
  int d = 4, o = 6, b = 63;
  while (*p && *p != ':') {  // defaults: d=, o=, b=
    char key = tolower(*p);
    if (p[1] == '=') {
      int v = atoi(p + 2);
      if (key == 'd' && v) d = v;
      if (key == 'o' && v) o = v;
      if (key == 'b' && v) b = v;
    }
    while (*p && *p != ',' && *p != ':') p++;
    if (*p == ',') p++;
  }
  if (*p != ':') return 0;
  p++;
  uint32_t whole = 4 * 60000UL / b;  // ms
  static const int8_t SEMI[] = {9, 11, 0, 2, 4, 5, 7};  // a b c d e f g
  int n = 0;
  while (*p && n < cap) {
    while (*p == ' ' || *p == ',') p++;
    if (!*p) break;
    int dur = d;
    if (isdigit(*p)) dur = strtol(p, (char **)&p, 10);
    char c = tolower(*p);
    if (!c) break;
    p++;
    int semi = -1;
    if (c >= 'a' && c <= 'g') semi = SEMI[c - 'a'];
    else if (c != 'p') return 0;
    if (*p == '#') {
      semi++;
      p++;
    }
    bool dot = false;
    if (*p == '.') {
      dot = true;
      p++;
    }
    int oct = o;
    if (isdigit(*p)) oct = *p++ - '0';
    if (*p == '.') {
      dot = true;
      p++;
    }
    uint32_t ms = whole / max(dur, 1);
    if (dot) ms += ms / 2;
    uint16_t hz = 0;
    if (semi >= 0) hz = (uint16_t)lroundf(440.0f * powf(2.0f, (12 * (oct + 1) + semi - 69) / 12.0f));
    out[n++] = {hz, (uint16_t)(ms > 65535 ? 65535 : ms)};
    while (*p && *p != ',') p++;
  }
  return n;
}

static Note parsed[96];

#ifdef HOST_BUILD
// The simulator: no timer, it just "plays" for as long as the notes last.
static uint32_t endAt = 0;
static bool loopForever = false;
void soundPlay(const Note *notes, int count, bool loop) {
  uint32_t total = 0;
  for (int i = 0; i < count; i++) total += notes[i].ms;
  endAt = millis() + total;
  loopForever = loop;
}
void soundStop() { endAt = 0, loopForever = false; }
bool soundPlaying() { return loopForever || (endAt && (int32_t)(millis() - endAt) < 0); }
#else
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static const Note *seq = nullptr;
static int seqLen = 0, idx = 0;
static bool looping = false;
static volatile bool playing = false;
static bool gapNext = false;
static uint32_t gapUs = 0;
static esp_timer_handle_t timer = nullptr;
static SemaphoreHandle_t lock = nullptr;

constexpr uint32_t GAP_MS = 12;  // between notes, so repeated ones are heard as two

// The esp_timer task: the next note, or the short silence after one.
static void step(void *) {
  xSemaphoreTake(lock, portMAX_DELAY);
  if (playing) {
    if (gapNext) {
      gapNext = false;
      buzzerTone(0);
      esp_timer_start_once(timer, gapUs);
    } else {
      if (idx >= seqLen && looping) idx = 0;
      if (idx >= seqLen) {
        buzzerTone(0);
        playing = false;
      } else {
        const Note &n = seq[idx++];
        uint32_t gap = n.hz && n.ms >= 3 * GAP_MS ? GAP_MS : 0;
        buzzerTone(n.hz);
        gapNext = gap > 0;
        gapUs = gap * 1000;
        esp_timer_start_once(timer, max(1UL, (unsigned long)(n.ms - gap)) * 1000);
      }
    }
  }
  xSemaphoreGive(lock);
}

static void ensureTimer() {
  if (timer) return;
  lock = xSemaphoreCreateMutex();
  esp_timer_create_args_t args = {};
  args.callback = step;
  args.name = "sound";
  esp_timer_create(&args, &timer);
}

void soundStop() {
  if (!timer) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  esp_timer_stop(timer);
  if (playing) buzzerTone(0);
  playing = false;
  xSemaphoreGive(lock);
}

void soundPlay(const Note *notes, int count, bool loop) {
  ensureTimer();
  soundStop();
  if (count <= 0) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  seq = notes;
  seqLen = count;
  idx = 0;
  looping = loop;
  gapNext = false;
  playing = true;
  esp_timer_start_once(timer, 100);  // the first note, from the timer task
  xSemaphoreGive(lock);
}

bool soundPlaying() { return playing; }
#endif

bool soundPlayRtttl(const char *rtttl, bool loop) {
  soundStop();
  int n = rtttlParse(rtttl, parsed, sizeof parsed / sizeof parsed[0]);
  if (!n) return false;
  soundPlay(parsed, n, loop);
  return true;
}

void soundMessage(uint8_t which) {
  static const Note CLASSIC[] = {{BUZZER_HZ, 60}, {0, 40}, {BUZZER_HZ * 4 / 3, 90}};
  switch (which) {
    case MSG_CLASSIC: soundPlay(CLASSIC, 3); break;
    case MSG_MESHTASTIC: soundPlayRtttl(RTTTL_MESHTASTIC); break;
    case MSG_MORSE: soundPlayRtttl(RTTTL_MORSE); break;
    case MSG_DING: soundPlayRtttl(RTTTL_DING); break;
    case MSG_MOZART: soundPlayRtttl(RTTTL_MOZART); break;
    default: break;  // Vibrate: no sound
  }
}
