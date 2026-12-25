#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <time.h>
#include "ble.h"
#include "clock.h"
#include "history.h"
#include "pins.h"
#include "power.h"
#include "sensors.h"

static Sample samples[HISTORY_LEN];
static int head = 0;   // next slot to write
static int count = 0;
static bool weather = false;
static uint32_t lastAt = 0;
static bool started = false;
static uint32_t savedAt = 0;  // millis() of the last periodic save

// The saved log, until the clock places it (oldest first)
static Sample *waiting = nullptr;
static int waitingCount = 0;
static uint32_t waitingLastUnix = 0;

static const char *const PATH = "/history.bin";
static const uint32_t MAGIC = 0x54534948;  // "HIST"
static const uint32_t PERIOD_S = HISTORY_PERIOD_MS / 1000;
static const uint32_t SAVE_EVERY_MS = 30 * 60 * 1000;

struct FileHeader {
  uint32_t magic;
  uint16_t itemSize, count;
  uint32_t lastUnix;  // when the newest sample was taken
};

static void *allocBig(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  return p ? p : malloc(n);
}

static Sample &slot(int i) { return samples[(head - count + i + HISTORY_LEN) % HISTORY_LEN]; }

void historyBegin() {
  File f = LittleFS.open(PATH, "r");
  if (!f) return;
  FileHeader h;
  if (f.read((uint8_t *)&h, sizeof h) == sizeof h && h.magic == MAGIC && h.itemSize == sizeof(Sample) &&
      h.count > 0 && h.count <= HISTORY_LEN && h.lastUnix) {
    waiting = (Sample *)allocBig(sizeof(Sample) * h.count);
    if (waiting) {
      waitingCount = f.read((uint8_t *)waiting, sizeof(Sample) * h.count) / sizeof(Sample);
      waitingLastUnix = h.lastUnix;
      if (!waitingCount) {
        free(waiting);
        waiting = nullptr;
      }
    }
  }
  f.close();
  Serial.printf("History: %d saved samples, waiting for the clock\n", waitingCount);
}

// Unix time of this session's newest sample (clock known)
static uint32_t newestUnix() { return time(nullptr) - (millis() - lastAt) / 1000; }

// The clock is known and this session has a sample: put the saved ones in front.
static void placeWaiting() {
  if (!waiting || !count || !clockValid()) return;
  uint32_t firstUnix = newestUnix() - (count - 1) * PERIOD_S;
  int32_t diff = (int32_t)(firstUnix - waitingLastUnix);
  int gap = max(0, (int)lroundf(diff / (float)PERIOD_S) - 1);
  if (diff > 0 && gap < HISTORY_LEN) {
    Sample *merged = (Sample *)allocBig(sizeof(Sample) * HISTORY_LEN);
    if (merged) {
      int total = waitingCount + gap + count, skip = max(0, total - HISTORY_LEN), n = 0;
      for (int k = skip; k < total; k++) {
        if (k < waitingCount) merged[n++] = waiting[k];
        else if (k < waitingCount + gap) merged[n++] = {0, 0, 0, 0, SAMPLE_GAP};
        else merged[n++] = slot(k - waitingCount - gap);
      }
      memcpy(samples, merged, sizeof(Sample) * n);
      count = n;
      head = n % HISTORY_LEN;
      free(merged);
      Serial.printf("History: %d saved samples back, %d min gap\n", waitingCount, gap * (int)PERIOD_S / 60);
    }
  } else {
    Serial.println("History: saved samples too old (or the clock went back), dropped");
  }
  free(waiting);
  waiting = nullptr;
  waitingCount = 0;
}

void historySave() {
  // Without the clock the samples couldn't be placed later; and saved ones
  // still waiting stay in the file as they are.
  if (!clockValid() || waiting || !count) return;
  File f = LittleFS.open(PATH, "w");
  if (!f) return;
  FileHeader h = {MAGIC, sizeof(Sample), (uint16_t)count, newestUnix()};
  f.write((const uint8_t *)&h, sizeof h);
  int start = (head - count + HISTORY_LEN) % HISTORY_LEN;
  int first = min(count, HISTORY_LEN - start);  // the ring in up to two pieces
  f.write((const uint8_t *)&samples[start], sizeof(Sample) * first);
  if (count > first) f.write((const uint8_t *)&samples[0], sizeof(Sample) * (count - first));
  f.close();
  savedAt = millis();
}

void historyService() {
  placeWaiting();
  if (started && millis() - lastAt < HISTORY_PERIOD_MS) return;
  lastAt = started ? lastAt + HISTORY_PERIOD_MS : millis();
  if (millis() - lastAt > HISTORY_PERIOD_MS) lastAt = millis();  // fell behind (long block)
  started = true;

  const Readings &r = sensorsRead();
  const BatteryInfo &b = battery();
  weather = r.bmeOk;
  Sample &s = samples[head];
  s.tempC10 = r.bmeOk ? (int16_t)lroundf(r.tempC * 10) : 0;
  s.humidity10 = r.bmeOk ? (uint16_t)lroundf(r.humidity * 10) : 0;
  s.pressure10 = r.bmeOk ? (uint16_t)lroundf(r.pressureHpa * 10) : 0;
  s.batteryMv = (uint16_t)lroundf(b.cell * 1000);
  s.flags = (b.usb ? SAMPLE_USB : 0) | (bluetoothOn() ? SAMPLE_BT : 0);
  head = (head + 1) % HISTORY_LEN;
  if (count < HISTORY_LEN) count++;

  if (millis() - savedAt >= SAVE_EVERY_MS) historySave();
}

uint32_t historyDueInMs() {
  uint32_t since = millis() - lastAt;
  return since >= HISTORY_PERIOD_MS ? 0 : HISTORY_PERIOD_MS - since;
}

int historyCount() { return count; }

const Sample &historyAt(int i) { return slot(i); }

bool historyHasWeather() { return weather; }

bool historyWaitingForClock() { return waiting != nullptr; }

void historySeries(float *out, int n, uint32_t spanMs, float (*field)(const Sample &)) {
  int slots = max(1, (int)(spanMs / HISTORY_PERIOD_MS));
  for (int c = 0; c < n; c++) {
    int from = c * slots / n;
    int to = max(from + 1, (c + 1) * slots / n);
    float sum = 0;
    int k = 0;
    for (int s = from; s < to; s++) {
      int i = count - slots + s;  // negative: before the first sample
      if (i < 0 || i >= count || (historyAt(i).flags & SAMPLE_GAP)) continue;
      sum += field(historyAt(i));
      k++;
    }
    out[c] = k ? sum / k : NAN;
  }
}

float pressureTrend3h() {
  const int span = 3 * 3600 * 1000 / HISTORY_PERIOD_MS;
  if (!weather || count <= span) return NAN;
  const Sample &now = historyAt(count - 1), &then = historyAt(count - 1 - span);
  if ((now.flags | then.flags) & SAMPLE_GAP) return NAN;
  return (now.pressure10 - then.pressure10) / 10.0f;
}

bool historyDrain(Drain &out) {
  if (!count) return false;
  // Back from the newest sample while on battery with Bluetooth as it is now
  uint8_t bt = historyAt(count - 1).flags & SAMPLE_BT;
  int first = count;
  while (first > 0) {
    uint8_t f = historyAt(first - 1).flags;
    if ((f & (SAMPLE_USB | SAMPLE_GAP)) || (f & SAMPLE_BT) != bt) break;
    first--;
  }
  // Just off the charger: let the cell settle first
  if (first > 0 && (historyAt(first - 1).flags & SAMPLE_USB))
    first += DRAIN_SETTLE_MIN * 60000 / HISTORY_PERIOD_MS;
  int n = count - first;
  out.bluetooth = bt;
  if (n < 16) return false;  // 30 min
  // Least squares: charge (%) against time (h)
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (int i = first; i < count; i++) {
    double x = (i - first) * (HISTORY_PERIOD_MS / 3600000.0);
    double y = batterySoc(historyAt(i).batteryMv / 1000.0f);
    sx += x, sy += y, sxx += x * x, sxy += x * y;
  }
  double den = n * sxx - sx * sx;
  if (den <= 0) return false;
  double slope = (n * sxy - sx * sy) / den;  // %/h, negative while draining
  double icept = (sy - slope * sx) / n, ssr = 0;
  for (int i = first; i < count; i++) {
    double x = (i - first) * (HISTORY_PERIOD_MS / 3600000.0);
    double r = batterySoc(historyAt(i).batteryMv / 1000.0f) - (icept + slope * x);
    ssr += r * r;
  }
  double se = sqrt(ssr / (n - 2) / (sxx - sx * sx / n));  // of the slope, %/h
  out.hours = (n - 1) * (HISTORY_PERIOD_MS / 3600000.0f);
  out.pctPerHour = max(0.0, -slope);
  out.mA = out.pctPerHour / 100.0f * BATT_CAPACITY_MAH;
  out.mAErr = se / 100.0f * BATT_CAPACITY_MAH;
  return true;
}
