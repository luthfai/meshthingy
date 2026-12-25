// The stationary node's traffic records (see traffic.h).
#include "traffic.h"
#if STATION
#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <time.h>
#include "clock.h"
#include "lora.h"

namespace {

const char *const PATH = "/traffic.bin";
constexpr uint32_t MAGIC = 0x31465254;  // "TRF1"
constexpr uint32_t SAVE_EVERY_MS = 60 * 60 * 1000UL;
constexpr uint32_t FLOOR_EVERY_MS = 30 * 1000UL;  // the radio's floor window

struct FileHeader {
  uint32_t magic;
  uint16_t itemSize, count;
};

TrafficBucket *ring = nullptr;  // PSRAM
int ringHead = 0, ringCount = 0;
TrafficBucket cur = {};
uint32_t curStart = 0, curRxAir = 0, curTxAir = 0;
float floorSum = 0;
int floorCount = 0;
uint32_t floorAt = 0, savedAt = 0;

PacketLog logRing[TRAFFIC_LOG];
int logHead = 0, logCount = 0;
Neighbour neighbours[TRAFFIC_NEIGHBOURS];
int neighbourCount = 0;
uint32_t typeHeard[TT_COUNT], typeSent[TT_COUNT];

void bump(uint16_t &n) {
  if (n < UINT16_MAX) n++;
}

int typeOf(uint32_t port) {
  switch (port) {
    case mt::PORT_TEXT: return TT_TEXT;
    case mt::PORT_POSITION: return TT_POSITION;
    case mt::PORT_NODEINFO: return TT_NODEINFO;
    case mt::PORT_ROUTING: return TT_ROUTING;
    case mt::PORT_TELEMETRY: return TT_TELEMETRY;
    case mt::PORT_TRACEROUTE: return TT_TRACEROUTE;
    case TRAFFIC_ENCRYPTED: return TT_ENCRYPTED;
    default: return TT_OTHER;
  }
}

TrafficBucket &stored(int i) { return ring[(ringHead - ringCount + i + TRAFFIC_BUCKETS) % TRAFFIC_BUCKETS]; }

void push(const TrafficBucket &b) {
  // The clock was ahead before (or went back): what's stored after now is wrong
  while (ringCount && stored(ringCount - 1).slot > b.slot) {
    ringHead = (ringHead + TRAFFIC_BUCKETS - 1) % TRAFFIC_BUCKETS;
    ringCount--;
  }
  ring[ringHead] = b;  // two with the same slot (a restart in between) are added up by the page
  ringHead = (ringHead + 1) % TRAFFIC_BUCKETS;
  if (ringCount < TRAFFIC_BUCKETS) ringCount++;
}

void startBucket(uint32_t slot) {
  cur = {};
  cur.slot = slot;
  curStart = millis();
  curRxAir = curTxAir = 0;
  floorSum = 0;
  floorCount = 0;
}

void load() {
  File f = LittleFS.open(PATH, "r");
  if (!f) return;
  FileHeader h;
  if (f.read((uint8_t *)&h, sizeof h) == sizeof h && h.magic == MAGIC && h.itemSize == sizeof(TrafficBucket) &&
      h.count <= TRAFFIC_BUCKETS) {
    ringCount = f.read((uint8_t *)ring, sizeof(TrafficBucket) * h.count) / sizeof(TrafficBucket);
    ringHead = ringCount % TRAFFIC_BUCKETS;
  }
  f.close();
  Serial.printf("Traffic: %d buckets loaded\n", ringCount);
}

void write() {
  savedAt = millis();
  if (!ring || !ringCount) return;
  File f = LittleFS.open(PATH, "w");
  if (!f) return;
  FileHeader h = {MAGIC, sizeof(TrafficBucket), (uint16_t)ringCount};
  f.write((const uint8_t *)&h, sizeof h);
  int start = (ringHead - ringCount + TRAFFIC_BUCKETS) % TRAFFIC_BUCKETS;
  int first = min(ringCount, TRAFFIC_BUCKETS - start);
  f.write((const uint8_t *)&ring[start], sizeof(TrafficBucket) * first);
  if (ringCount > first) f.write((const uint8_t *)&ring[0], sizeof(TrafficBucket) * (ringCount - first));
  f.close();
}

Neighbour &neighbour(uint8_t low) {
  int oldest = 0;
  for (int i = 0; i < neighbourCount; i++) {
    if (neighbours[i].low == low) return neighbours[i];
    if ((int32_t)(neighbours[i].lastMs - neighbours[oldest].lastMs) < 0) oldest = i;
  }
  Neighbour &n = neighbourCount < TRAFFIC_NEIGHBOURS ? neighbours[neighbourCount++] : neighbours[oldest];
  n = {};
  n.low = low;
  return n;
}

int hopsTaken(const mt::Header &h) { return h.hopStart && h.hopLimit <= h.hopStart ? h.hopStart - h.hopLimit : -1; }

}  // namespace

void trafficBegin() {
  ring = (TrafficBucket *)heap_caps_malloc(sizeof(TrafficBucket) * TRAFFIC_BUCKETS, MALLOC_CAP_SPIRAM);
  if (ring) load();
  startBucket(0);
  savedAt = millis();
}

void trafficHeard(const mt::Header &h, Heard kind, float snr, float rssi, uint32_t airMs) {
  bump(cur.rx);
  if (kind == Heard::Dupe) bump(cur.dupes);
  if (kind == Heard::Echo) bump(cur.echoes);
  curRxAir += airMs;
  // Whoever transmitted this copy: the sender itself on the first hop, else the relay
  bool firstHop = kind != Heard::Echo && hopsTaken(h) == 0;
  uint8_t low = firstHop ? h.from & 0xFF : h.relayNode;
  if (!low && !firstHop) return;  // relayed by firmware that doesn't say
  Neighbour &n = neighbour(low);
  if (firstHop) n.num = h.from;
  n.snr = n.heard ? n.snr + (snr - n.snr) / 8 : snr;
  n.rssi = n.heard ? n.rssi + (rssi - n.rssi) / 8 : rssi;
  n.heard++;
  if (kind == Heard::Echo) n.echoes++;
  n.lastMs = millis();
  if (kind != Heard::Dupe) return;
  for (int i = 0; i < logCount; i++) {
    PacketLog &p = const_cast<PacketLog &>(trafficLogAt(i));
    if (p.id != h.id || p.from != h.from) continue;
    if (p.copies < 255) p.copies++;
    return;
  }
}

void trafficPacket(const mt::Header &h, size_t len, float snr, float rssi, uint32_t port, int channel, Fate fate) {
  typeHeard[typeOf(port)]++;
  if (fate == Fate::Dropped) bump(cur.dropped);
  PacketLog &p = logRing[logHead];
  logHead = (logHead + 1) % TRAFFIC_LOG;
  if (logCount < TRAFFIC_LOG) logCount++;
  int hops = hopsTaken(h);
  p = {};
  p.atMs = millis();
  p.from = h.from;
  p.to = h.to;
  p.id = h.id;
  p.port = port > TRAFFIC_ENCRYPTED ? 0 : port;
  p.channel = channel;
  p.hops = hops;
  p.hopLimit = h.hopLimit;
  p.relayNode = hops == 0 ? h.from & 0xFF : h.relayNode;
  p.len = len;
  p.copies = 1;
  p.viaMqtt = h.viaMqtt;
  p.rssi = lroundf(rssi);
  p.snr = snr;
  p.fate = fate;
}

void trafficFate(uint32_t from, uint32_t id, Fate fate) {
  if (fate == Fate::Relayed) bump(cur.relayed);
  if (fate == Fate::Covered) bump(cur.covered);
  if (fate == Fate::Dropped) bump(cur.dropped);
  for (int i = 0; i < logCount; i++) {
    PacketLog &p = const_cast<PacketLog &>(trafficLogAt(i));
    if (p.id != id || p.from != from) continue;
    p.fate = fate;
    return;
  }
}

void trafficSent(bool relay, uint32_t port, uint32_t airMs) {
  curTxAir += airMs;
  if (relay) return;  // counted by trafficFate()
  bump(cur.own);
  typeSent[typeOf(port)]++;
}

void trafficBad() { bump(cur.bad); }

TrafficBucket trafficNow() {
  TrafficBucket b = cur;
  uint32_t ms = max((uint32_t)1, (uint32_t)(millis() - curStart));
  b.secs = min((uint32_t)(ms / 1000), (uint32_t)UINT16_MAX);
  b.busy = min(10000.0f, (curRxAir + curTxAir) * 10000.0f / ms);
  b.air = min(10000.0f, curTxAir * 10000.0f / ms);
  b.floor = floorCount ? lroundf(floorSum / floorCount) : 0;
  return b;
}

void trafficService() {
  uint32_t now = millis();
  if (now - floorAt >= FLOOR_EVERY_MS) {
    floorAt = now;
    float f = loraDiag().rssiFloor;
    if (f < 0) floorSum += f, floorCount++;
  }
  // Until the clock is known the first bucket just runs on
  if (!clockValid()) return;
  uint32_t slot = (uint32_t)time(nullptr) / TRAFFIC_BUCKET_S;
  if (!cur.slot) cur.slot = slot;
  if (slot == cur.slot) return;
  if (ring) push(trafficNow());
  startBucket(slot);
  if (now - savedAt >= SAVE_EVERY_MS) write();
}

void trafficSave() {
  if (ring && cur.slot) {
    push(trafficNow());
    startBucket(cur.slot);
  }
  write();
}

int trafficBucketCount() { return ringCount; }
const TrafficBucket &trafficBucketAt(int i) { return stored(i); }
int trafficLogCount() { return logCount; }
const PacketLog &trafficLogAt(int i) { return logRing[(logHead - 1 - i + 2 * TRAFFIC_LOG) % TRAFFIC_LOG]; }
int trafficNeighbourCount() { return neighbourCount; }
const Neighbour &trafficNeighbourAt(int i) { return neighbours[i]; }
uint32_t trafficTypeHeard(int type) { return typeHeard[type]; }
uint32_t trafficTypeSent(int type) { return typeSent[type]; }
#endif
