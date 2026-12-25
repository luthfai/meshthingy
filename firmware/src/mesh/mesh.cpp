// Meshtastic-compatible mesh node (see mesh.h). Routing follows stock
// firmware's CLIENT role (FloodingRouter / NextHopRouter / ReliableRouter):
//  - every packet not from or to us, with hops left, is relayed once after an
//    SNR-weighted delay (weak signals relay first: they're likely further out),
//    unless another node is heard relaying it first;
//  - our direct messages ask for an ACK and are sent up to 3 times; hearing a
//    neighbour relay one counts as an implicit ACK;
//  - node info every 3 h, and to any node we hear without knowing its name;
//    position every 15 min if shared; device telemetry every hour.
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <math.h>
#include <time.h>
#include "clock.h"
#include "lora.h"
#include "mesh.h"
#include "meshproto.h"
#if __has_include("owner.h")
#include "owner.h"  // local defaults: region, channel set
#endif
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "traffic.h"

namespace {

using mt::Header;

constexpr int MAX_NODES = MESH_NODE_CAP;
constexpr int MAX_MESSAGES = 40;
constexpr int SEEN_SLOTS = 128;
constexpr uint32_t SEEN_MS = 10 * 60 * 1000UL;
constexpr int TX_SLOTS = 8;
constexpr uint8_t SENDS = 3;  // transmissions of a direct message without an ACK
constexpr uint32_t NODEINFO_EVERY_MS = 3 * 3600 * 1000UL;
constexpr uint32_t POSITION_EVERY_MS = 15 * 60 * 1000UL;
constexpr uint32_t TELEMETRY_EVERY_MS = 60 * 60 * 1000UL;
constexpr uint32_t FIRST_NODEINFO_MS = 15 * 1000UL;  // after the radio starts
constexpr uint32_t FIRST_POSITION_MS = 45 * 1000UL;
constexpr uint32_t FIRST_TELEMETRY_MS = 75 * 1000UL;
constexpr uint32_t INFO_REPLY_GAP_MS = 12 * 3600 * 1000UL;  // per node, as stock firmware
constexpr uint32_t INFO_ASK_GAP_MS = 6 * 3600 * 1000UL;     // asking an unnamed node
constexpr uint32_t INFO_ASK_SPACING_MS = 10 * 60 * 1000UL;  // ...any node, at most this often (stock's base)
constexpr float ASK_MAX_UTIL = 25;                          // ...and not on a busy channel, % (stock's limit)
constexpr uint32_t SAVE_DELAY_MS = 60 * 1000UL;
// Just hearing nodes: a repeater hears one every few seconds, all day, and
// writing the file holds up the radio, so the station does it less often.
constexpr uint32_t SAVE_HEARD_MS = STATION ? 15 * 60 * 1000UL : SAVE_DELAY_MS;
constexpr uint32_t GPS_FRESH_MS = 30 * 60 * 1000UL;
constexpr uint32_t BUCKET_MS = 10 * 60 * 1000UL;  // airtime kept for 6 buckets = 1 h
constexpr uint32_t PROCESSING_MS = 4500;          // Meshtastic's allowance in ACK timeouts
constexpr uint8_t CW_MIN = 3, CW_MAX = 8;         // contention window, as powers of 2
constexpr int8_t MAX_DBM = 22;                    // SX1262
constexpr uint32_t APPROX_PRECISION = 13;         // stock default on the public channel
const char *const NODES_FILE = "/nodes.bin";
const char *const MESSAGES_FILE = "/messages.bin";
constexpr uint32_t FILE_MAGIC = 0x6D736831;  // "msh1"

struct NodeEntry {
  MeshNode n;
  uint32_t infoReplyMs, infoAskMs;  // 0 = never
  MeshNodeExtra x;                  // this session only
};

struct TxItem {
  bool used;
  bool relay;        // someone else's packet
  bool wantAck;      // ours, to one node: retried until ACKed
  bool awaitingAck;  // sent; dueMs is then the retry / give-up time
  bool late;         // ROUTER_LATE: already moved behind the others
  uint8_t sendsLeft;
  uint8_t len;
  uint16_t port;     // ours only
  float snr;         // relays: as we heard it
  uint32_t from, id;
  uint32_t dueMs;
  uint8_t buf[mt::MAX_PACKET];
};

struct Seen {
  uint32_t from, id, atMs;
};

bool active = false;
bool radioFailed = false;
uint32_t ourNum = 0;
uint8_t mac[6];
char longName[40], shortName[5];
struct Channel {
  mt::ChannelSettings s;  // as configured: name ("" on the primary = the preset's), key, precision
  mt::Key key;
  uint8_t hash;
};
Channel channels[mt::MAX_CHANNELS];  // 0 is the primary: the frequency, our broadcasts
int channelCount = 1;
bool okToMqtt = false;  // the channel set says our packets may be gated to MQTT
const mt::Region *region = &mt::REGIONS[0];
const mt::Preset *preset = &mt::PRESETS[0];
float frequency = 0;
int8_t txPower = 0;
uint32_t slotMs = 28;

// Most recently heard first
#if STATION
NodeEntry *nodes = nullptr;  // PSRAM: allocated by meshBegin()
#else
NodeEntry nodes[MAX_NODES];
#endif
int nodeCount = 0;
MeshMessage messages[MAX_MESSAGES];  // ring
int messageCount = 0, messageHead = 0;
Seen seen[SEEN_SLOTS];
int seenNext = 0;
TxItem txq[TX_SLOTS];
TxItem *sending = nullptr;
uint32_t txAir[6], rxAir[6], airBucket = 0, airBucketAt = 0;
uint32_t clockMs = 0, clockWraps = 0;  // millis() starts over every 49.7 days
MeshStats stats;

uint32_t nextNodeInfo = 0, nextPosition = 0, nextTelemetry = 0, lastAskMs = 0;
bool dirty = false;
uint32_t saveAt = 0;
bool alertPending = false;
MeshMessage alert;
void (*messageHooks[3])(const MeshMessage &);
void (*statusHook)(uint32_t, MsgStatus) = nullptr;
void (*sentHook)(const MeshMessage &) = nullptr;
void (*routingHook)(const mt::Header &, const mt::Data &, float, uint8_t) = nullptr;

bool due(uint32_t at, uint32_t now) { return (int32_t)(now - at) >= 0; }

uint32_t unixNow() { return clockValid() ? (uint32_t)time(nullptr) : 0; }

void markDirty(uint32_t delayMs = SAVE_DELAY_MS) {
  uint32_t at = millis() + delayMs;
  if (!dirty || (int32_t)(at - saveAt) < 0) saveAt = at;
  dirty = true;
}

// Copies at most cap-1 bytes without cutting a UTF-8 character in half.
void copyUtf8(char *dst, size_t cap, const uint8_t *src, size_t len) {
  if (len >= cap) {
    len = cap - 1;
    while (len && (src[len] & 0xC0) == 0x80) len--;  // src[len] continues a character
  }
  memcpy(dst, src, len);
  dst[len] = 0;
}

// ---- airtime, for the duty-cycle limit and the stats ----

void rotateAir() {
  while (millis() - airBucketAt >= BUCKET_MS) {  // by difference: still right after millis() wraps
    airBucketAt += BUCKET_MS;
    airBucket = (airBucket + 1) % 6;
    txAir[airBucket] = rxAir[airBucket] = 0;
  }
}

float airPercent(const uint32_t *buckets) {
  rotateAir();
  uint32_t sum = 0;
  for (int i = 0; i < 6; i++) sum += buckets[i];
  return sum * 100.0f / (6 * BUCKET_MS);
}

void addAir(uint32_t *buckets, uint32_t ms) {
  rotateAir();
  buckets[airBucket] += ms;
}

bool dutyCycleExceeded() { return region->dutyCycle < 100 && airPercent(txAir) >= region->dutyCycle; }

// ---- nodes, messages, duplicates ----

NodeEntry *findEntry(uint32_t num) {
  for (int i = 0; i < nodeCount; i++)
    if (nodes[i].n.num == num) return &nodes[i];
  return nullptr;
}

// Moves the node to the front (creating it, or replacing the stalest one).
NodeEntry *heardNode(uint32_t num) {
  int i = 0;
  while (i < nodeCount && nodes[i].n.num != num) i++;
  NodeEntry e;
  if (i < nodeCount) {
    e = nodes[i];
  } else {
    memset(&e, 0, sizeof e);
    e.n.num = num;
    e.n.hops = -1;
    if (nodeCount < MAX_NODES) nodeCount++;
    i = nodeCount - 1;
  }
  memmove(&nodes[1], &nodes[0], i * sizeof(NodeEntry));
  nodes[0] = e;
  return &nodes[0];
}

MeshMessage &addMessage() {
  MeshMessage &m = messages[messageHead];
  messageHead = (messageHead + 1) % MAX_MESSAGES;
  if (messageCount < MAX_MESSAGES) messageCount++;
  memset(&m, 0, sizeof m);
  markDirty();
  return m;
}

MeshMessage *findOurMessage(uint32_t id) {
  for (int i = 0; i < messageCount; i++) {
    MeshMessage &m = const_cast<MeshMessage &>(meshMessageAt(i));
    if (m.from == ourNum && m.id == id) return &m;
  }
  return nullptr;
}

void setStatus(uint32_t id, MsgStatus s) {
  MeshMessage *m = findOurMessage(id);
  if (!m || m->status == MsgStatus::Delivered) return;
  if (s == MsgStatus::Failed && m->status == MsgStatus::Relayed) return;  // it got out at least
  m->status = s;
  markDirty();
  if (statusHook) statusHook(id, s);
}

bool wasSeen(uint32_t from, uint32_t id) {
  uint32_t now = millis();
  for (const Seen &s : seen)
    if (s.id == id && s.from == from && s.atMs && (int32_t)(now - s.atMs) < (int32_t)SEEN_MS) return true;  // atMs may be 1 ms ahead
  return false;
}

void rememberSeen(uint32_t from, uint32_t id) {
  seen[seenNext] = {from, id, millis() | 1};
  seenNext = (seenNext + 1) % SEEN_SLOTS;
}

// ---- sending ----

TxItem *allocTx() {
  for (TxItem &t : txq)
    if (!t.used) {
      memset(&t, 0, offsetof(TxItem, buf));
      t.used = true;
      return &t;
    }
  return nullptr;
}

uint32_t newPacketId() {
  uint32_t id;
  do id = esp_random();
  while (!id);
  return id;
}

// Builds, encrypts and queues one of our packets. hopLimit 0 = neighbours only.
const char *channelName(int i) {
  const char *n = channels[i].s.name;
  return *n ? n : i == 0 ? preset->name : "?";
}

bool sendData(uint32_t to, uint32_t port, const uint8_t *payload, size_t len, bool wantAck, bool wantResponse,
              uint32_t requestId, uint8_t hopLimit, uint8_t channel = 0, uint32_t id = 0,
              uint32_t *idOut = nullptr, bool ackBroadcast = false) {
  if (!active || channel >= channelCount) return false;
  TxItem *t = allocTx();
  if (!t) return false;
  mt::Data d = {};
  d.port = port;
  d.payload = payload;
  d.payloadLen = len;
  d.wantResponse = wantResponse;
  d.requestId = requestId;
  d.hasBitfield = true;  // as stock firmware sends it: want_response, ok_to_mqtt
  d.bitfield = (wantResponse ? 2 : 0) | (okToMqtt ? 1 : 0);
  size_t n = mt::dataEncode(d, t->buf + mt::HEADER_LEN, mt::MAX_ENCRYPTED);
  if (!n) {
    t->used = false;
    return false;
  }
  uint32_t pktId = id ? id : newPacketId();
  // A broadcast only wants an ACK when the phone app asks (as stock): it is
  // retried until someone is heard rebroadcasting it (the implicit ACK).
  wantAck = wantAck && (to != MESH_BROADCAST || ackBroadcast);
  const Channel &c = channels[channel];
  Header h = {to, ourNum, pktId, hopLimit, hopLimit, wantAck, false, c.hash, 0, (uint8_t)(ourNum & 0xFF)};
  mt::headerWrite(h, t->buf);
  mt::crypt(c.key, ourNum, pktId, t->buf + mt::HEADER_LEN, n);
  t->len = mt::HEADER_LEN + n;
  t->from = ourNum;
  t->id = pktId;
  t->port = port;
  t->wantAck = wantAck;
  t->sendsLeft = wantAck ? SENDS : 1;
  t->dueMs = millis() + random(0, 1 << CW_MIN) * slotMs;
  rememberSeen(ourNum, pktId);
  if (idOut) *idOut = pktId;
  return true;
}

int relayWindow(float snr) { return constrain(map((long)snr, -20, 10, CW_MIN, CW_MAX), CW_MIN, CW_MAX); }

bool queueRelay(const uint8_t *buf, size_t len, const Header &h, float snr) {
  TxItem *t = allocTx();
  if (!t) return false;
  memcpy(t->buf, buf, len);
  t->len = len;
  Header r = h;
  r.hopLimit--;
  r.relayNode = ourNum & 0xFF;
  r.nextHop = 0;  // we keep no routes: let it flood on
  mt::headerWrite(r, t->buf);
  t->relay = true;
  t->from = h.from;
  t->id = h.id;
  t->sendsLeft = 1;
  t->snr = snr;
  int cw = relayWindow(snr);
  // As stock: a ROUTER goes ahead of everyone else's window
  if (settings.meshRole == ROLE_ROUTER) t->dueMs = millis() + random(0, 2 * cw) * slotMs;
  else t->dueMs = millis() + 2 * CW_MAX * slotMs + random(0, 1 << cw) * slotMs;
  return true;
}

// Someone relayed it before us. As a CLIENT, we don't then; a ROUTER always
// does; a ROUTER_LATE does too, but after everyone else's window.
void relayedByOther(uint32_t from, uint32_t id) {
  if (settings.meshRole == ROLE_ROUTER) return;
  for (TxItem &t : txq) {
    if (!t.used || !t.relay || t.from != from || t.id != id || &t == sending) continue;
    if (settings.meshRole == ROLE_ROUTER_LATE) {
      if (!t.late) t.dueMs = millis() + (2 * CW_MAX + (1 << relayWindow(t.snr))) * slotMs;
      t.late = true;
    } else {
      t.used = false;
      trafficFate(from, id, Fate::Covered);
    }
  }
}

uint32_t ackTimeoutMs(size_t len) {
  return 2 * loraAirtimeMs(len) + ((1 << CW_MIN) + 2 * CW_MAX + (1 << ((CW_MAX + CW_MIN) / 2))) * slotMs + PROCESSING_MS;
}

uint8_t hopsForReply(const Header &h) {
  int limit = settings.hopLimit;
  if (!h.hopStart || h.hopLimit > h.hopStart) return limit;
  int used = h.hopStart - h.hopLimit;
  if (used > limit) return min(used, 7);
  if (used + 2 < limit) return used + 2;
  return limit;
}

void sendNodeInfo(uint32_t to, bool wantResponse, uint8_t hopLimit, uint8_t channel = 0) {
  mt::User u = {};
  snprintf(u.id, sizeof u.id, "!%08lx", (unsigned long)ourNum);
  strlcpy(u.longName, longName, sizeof u.longName);
  strlcpy(u.shortName, shortName, sizeof u.shortName);
  u.hwModel = mt::HW_PRIVATE;
  u.role = meshRoleCode();
  uint8_t buf[96];
  size_t n = mt::userEncode(u, mac, buf, sizeof buf);
  if (n) sendData(to, mt::PORT_NODEINFO, buf, n, false, wantResponse, 0, hopLimit, channel);
}

// time 0 = unknown (an old fix: the receiver keeps its own heard time).
// source: Position.location_source, 1 = manual (fixed), 2 = internal GPS.
bool sendPositionAt(double lat, double lng, float altM, uint32_t time, uint32_t source = 2) {
  if (settings.sharePos == SHARE_OFF) return false;
  // Approx: the primary channel's precision if its channel set gave one (15 in Taiwan)
  uint32_t approx = channels[0].s.precision && channels[0].s.precision < 32 ? channels[0].s.precision : APPROX_PRECISION;
  uint32_t bits = settings.sharePos == SHARE_EXACT ? 32 : approx;
  mt::Position p = {};
  p.hasLatLon = true;
  p.lat = mt::truncateCoord((int32_t)lround(lat * 1e7), bits);
  p.lon = mt::truncateCoord((int32_t)lround(lng * 1e7), bits);
  p.hasAlt = settings.sharePos == SHARE_EXACT;
  p.alt = lroundf(altM);
  p.time = time;
  p.precision = bits;
  p.source = source;
  uint8_t buf[64];
  size_t n = mt::positionEncode(p, buf, sizeof buf);
  if (n) sendData(MESH_BROADCAST, mt::PORT_POSITION, buf, n, false, false, 0, settings.hopLimit);
  return n > 0;
}

void sendPosition() {
  double lat, lng;
  float alt;
  bool manual;
  if (settings.sharePos == SHARE_OFF || !meshOwnPosition(lat, lng, alt, &manual)) return;
  sendPositionAt(lat, lng, alt, unixNow(), manual ? 1 : 2);
}

// Stock nodes without a GPS take the time from positions they hear, if those
// came from a GPS (location_source internal / external), on the primary
// channel. Only while the clock isn't set from something better.
void maybeClockFromMesh(const mt::Position &p, uint8_t channel) {
  if (channel != 0 || p.source < 2 || p.time < 1700000000u) return;
  clockSetFromMesh(p.time);
}

void sendTelemetry() {
  const BatteryInfo &b = battery();
  mt::Telemetry t = {};
  t.time = unixNow();
  t.hasDevice = t.hasBattery = t.hasVoltage = true;
  t.battery = b.usb ? 101 : b.percent;
  t.voltage = b.cell;
  t.chUtil = airPercent(rxAir) + airPercent(txAir);
  t.airUtilTx = airPercent(txAir);
  t.uptime = (((uint64_t)clockWraps << 32) | millis()) / 1000;
  uint8_t buf[64];
  size_t n = mt::telemetryEncode(t, buf, sizeof buf);
  if (n) sendData(MESH_BROADCAST, mt::PORT_TELEMETRY, buf, n, false, false, 0, settings.hopLimit);
}

void sendAck(const Header &h, uint8_t channel) {
  uint8_t buf[4];
  size_t n = mt::routingAckEncode(buf, sizeof buf);
  sendData(h.from, mt::PORT_ROUTING, buf, n, false, false, h.id, hopsForReply(h), channel);
}

// ---- receiving ----

void ackReceived(uint32_t requestId, uint32_t errorReason) {
  for (TxItem &t : txq)
    if (t.used && !t.relay && t.id == requestId && &t != sending) t.used = false;
  setStatus(requestId, errorReason ? MsgStatus::Failed : MsgStatus::Delivered);
}

// Our own packet, relayed back to us: an implicit ACK.
void heardOurPacket(uint32_t id) {
  for (TxItem &t : txq)
    if (t.used && !t.relay && t.id == id && t.awaitingAck) t.used = false;
  MeshMessage *m = findOurMessage(id);
  if (m && (m->status == MsgStatus::Sent || m->status == MsgStatus::Queued)) setStatus(id, MsgStatus::Relayed);
}

void addTextMessage(const Header &h, const mt::Data &d, float snr, const NodeEntry *e, uint8_t channel) {
  MeshMessage &m = addMessage();
  m.from = h.from;
  m.to = h.to;
  m.id = h.id;
  m.channel = channel;
  m.time = unixNow();
  m.atMs = millis() | 1;
  m.snr = snr;
  m.hops = e->n.hops;
  m.status = MsgStatus::Received;
  m.unread = true;
  copyUtf8(m.text, sizeof m.text, d.payload, d.payloadLen);
  bool direct = h.to == ourNum;
  if (settings.meshAlerts == ALERT_ALL || (settings.meshAlerts == ALERT_DIRECT && direct)) {
    alert = m;
    alertPending = true;
  }
  for (auto h : messageHooks)
    if (h) h(m);
  Serial.printf("Mesh:    %s from !%08lx on %s: %s\n", direct ? "DM" : "msg", (unsigned long)h.from,
                channelName(channel), m.text);
}

// May we ask a node for its name now? The question floods the whole mesh, so
// stock's limits apply: one per 10 min, stretched when over 40 nodes are around
// (Default::congestionScalingCoefficient), none with a full node list or a busy
// channel, and none from routers. Until December 2026 this was one a minute,
// full list or not: 97 % of what one station sent was these questions.
bool mayAskInfo(uint32_t now) {
  if (settings.meshRole != ROLE_CLIENT || nodeCount >= MAX_NODES) return false;
  if (airPercent(rxAir) + airPercent(txAir) > ASK_MAX_UTIL) return false;
  if (!lastAskMs) return true;
  int online = 0;  // heard in the last 2 h, as stock counts them
  for (int i = 0; i < nodeCount; i++) online += nodes[i].n.heardMs && now - nodes[i].n.heardMs < 2 * 3600 * 1000UL;
  // per node over 40: 2^SF / (kHz x 100)
  float perNode = (float)(1 << preset->sf) / (preset->bwKHz * 100);
  float stretch = online > 40 ? 1 + (online - 40) * perNode : 1;
  return now - lastAskMs > INFO_ASK_SPACING_MS * stretch;
}

// Replies (ACKs, node info) go out on the channel the request came in on.
void handleData(const Header &h, const mt::Data &d, float snr, NodeEntry *e, uint8_t channel) {
  bool toUs = h.to == ourNum;
  e->n.channel = channel;  // our direct messages to this node use it
  bool toAll = h.to == MESH_BROADCAST;
  uint32_t now = millis();
  switch (d.port) {
    case mt::PORT_TEXT:
      if (toUs || toAll) addTextMessage(h, d, snr, e, channel);
      break;
    case mt::PORT_NODEINFO: {
      mt::User u;
      if (mt::userDecode(d.payload, d.payloadLen, u) && u.shortName[0]) {
        strlcpy(e->n.longName, u.longName, sizeof e->n.longName);
        strlcpy(e->n.shortName, u.shortName, sizeof e->n.shortName);
        e->n.hasUser = true;
        e->x.role = u.role;
      }
      if (d.wantResponse && (toUs || toAll) && (!e->infoReplyMs || now - e->infoReplyMs > INFO_REPLY_GAP_MS)) {
        e->infoReplyMs = now | 1;
        sendNodeInfo(h.from, false, hopsForReply(h), channel);
      }
      break;
    }
    case mt::PORT_POSITION: {
      mt::Position p;
      if (mt::positionDecode(d.payload, d.payloadLen, p) && p.hasLatLon) {
        e->n.hasPos = true;
        e->n.lat = p.lat;
        e->n.lon = p.lon;
        e->n.alt = p.alt;
      }
      maybeClockFromMesh(p, channel);
      break;
    }
    case mt::PORT_TELEMETRY: {
      mt::Telemetry t;
      if (mt::telemetryDecode(d.payload, d.payloadLen, t) && t.hasDevice) {
        if (t.hasBattery) e->n.battery = t.battery;
        if (t.hasVoltage) e->n.voltage = t.voltage;
      }
      break;
    }
    case mt::PORT_ROUTING: {
      uint32_t reason;
      if (toUs && d.requestId && mt::routingDecode(d.payload, d.payloadLen, reason)) ackReceived(d.requestId, reason);
      if (toUs && routingHook) routingHook(h, d, snr, channel);
      break;
    }
    default:
      break;
  }
  if (toUs && h.wantAck && d.port != mt::PORT_ROUTING) sendAck(h, channel);
  // Heard a node we can't name: introduce ourselves and ask, as stock firmware does
  if (!e->n.hasUser && d.port != mt::PORT_NODEINFO && e->n.hops <= settings.hopLimit + 2 &&
      (!e->infoAskMs || now - e->infoAskMs > INFO_ASK_GAP_MS) && mayAskInfo(now)) {
    e->infoAskMs = lastAskMs = now | 1;
    sendNodeInfo(h.from, true, settings.hopLimit, channel);
  }
}

void handlePacket(const uint8_t *buf, size_t len, float snr, float rssi) {
  stats.rx++;
  uint32_t airMs = loraAirtimeMs(len);
  addAir(rxAir, airMs);
  Header h;
  mt::headerRead(buf, h);
  if (h.from == ourNum) {
    stats.rxDupe++;
    stats.echoes++;
    Serial.printf("Mesh:    our packet %lu heard rebroadcast (RSSI %.0f, SNR %.1f): our TX is heard\n",
                  (unsigned long)h.id, rssi, snr);
    heardOurPacket(h.id);
    trafficHeard(h, Heard::Echo, snr, rssi, airMs);
    return;
  }
  if (h.to == ourNum && !wasSeen(h.from, h.id)) {
    stats.toUs++;
    Serial.printf("Mesh:    packet for us from !%08lx (RSSI %.0f, SNR %.1f)\n", (unsigned long)h.from, rssi, snr);
  }
  if (wasSeen(h.from, h.id)) {
    stats.rxDupe++;
    trafficHeard(h, Heard::Dupe, snr, rssi, airMs);
    relayedByOther(h.from, h.id);
    return;
  }
  trafficHeard(h, Heard::New, snr, rssi, airMs);
  rememberSeen(h.from, h.id);

  NodeEntry *e = heardNode(h.from);
  e->n.heardTime = unixNow();
  e->n.heardMs = millis() | 1;
  e->n.snr = snr;
  e->n.rssi = lroundf(rssi);
  e->n.viaMqtt = h.viaMqtt;
  e->n.hops = (h.hopStart && h.hopLimit <= h.hopStart) ? h.hopStart - h.hopLimit : -1;
  e->x.packets++;
  e->x.via = e->n.hops == 0 ? 0 : h.relayNode;
  markDirty(SAVE_HEARD_MS);

  // The hash only narrows it down (it's one byte): try each channel it matches.
  bool decoded = false;
  uint32_t port = TRAFFIC_ENCRYPTED;
  int channel = -1;
  for (int c = 0; c < channelCount && !decoded; c++) {
    if (channels[c].hash != h.channel) continue;
    uint8_t plain[mt::MAX_PACKET];
    size_t n = len - mt::HEADER_LEN;
    memcpy(plain, buf + mt::HEADER_LEN, n);
    mt::crypt(channels[c].key, h.from, h.id, plain, n);
    mt::Data d;
    if (mt::dataDecode(plain, n, d)) {
      decoded = true;
      port = d.port;
      channel = c;
      handleData(h, d, snr, e, c);
    }
  }
  if (!decoded) stats.rxOther++;

  Fate fate;
  if (h.to == ourNum) fate = Fate::ForUs;
  else if (h.hopLimit == 0 || !h.id) fate = Fate::LastHop;
  else if (h.nextHop != 0 && h.nextHop != (ourNum & 0xFF)) fate = Fate::Elsewhere;
  else fate = queueRelay(buf, len, h, snr) ? Fate::Pending : Fate::Dropped;
  trafficPacket(h, len, snr, rssi, port, channel, fate);
}

// ---- the radio's side ----

void txFinished(bool ok) {
  TxItem *t = sending;
  sending = nullptr;
  if (!t) return;
  if (!ok) {  // the radio never reported the end: try again shortly
    t->dueMs = millis() + 2000;
    return;
  }
  stats.tx++;
  trafficSent(t->relay, t->port, loraAirtimeMs(t->len));
  if (t->relay) {
    stats.relayed++;
    trafficFate(t->from, t->id, Fate::Relayed);
  }
  else setStatus(t->id, MsgStatus::Sent);
  if (t->wantAck) {
    t->sendsLeft--;
    t->awaitingAck = true;
    t->dueMs = millis() + ackTimeoutMs(t->len);
  } else {
    t->used = false;
  }
}

void serviceRetries(uint32_t now) {
  for (TxItem &t : txq) {
    if (!t.used || !t.awaitingAck || !due(t.dueMs, now)) continue;
    if (t.sendsLeft) {
      t.awaitingAck = false;  // send the same packet again
      t.dueMs = now;
    } else {
      t.used = false;
      setStatus(t.id, MsgStatus::Failed);
    }
  }
}

void transmitNext(uint32_t now) {
  if (sending || loraTransmitting()) return;
  TxItem *next = nullptr;
  for (TxItem &t : txq)
    if (t.used && !t.awaitingAck && due(t.dueMs, now) && (!next || (int32_t)(t.dueMs - next->dueMs) < 0)) next = &t;
  if (!next) return;
  if (dutyCycleExceeded()) {
    if (next->relay) {
      next->used = false;
      trafficFate(next->from, next->id, Fate::Dropped);
    }
    else next->dueMs = now + 60000;
    return;
  }
  if (!loraChannelFree()) {
    next->dueMs = now + random(1, 1 << CW_MIN) * slotMs;
    loraStartReceive();
    return;
  }
  if (loraTransmit(next->buf, next->len)) {
    sending = next;
    addAir(txAir, loraAirtimeMs(next->len));
  } else {
    next->used = false;
    if (next->relay) trafficFate(next->from, next->id, Fate::Dropped);
  }
}

// ---- storage ----

struct FileHeader {
  uint32_t magic;
  uint16_t itemSize, count;
};

bool storageOk = false;

void saveFile(const char *path, const void *items, uint16_t itemSize, uint16_t count) {
  File f = LittleFS.open(path, "w");
  if (!f) return;
  FileHeader h = {FILE_MAGIC, itemSize, count};
  f.write((const uint8_t *)&h, sizeof h);
  f.write((const uint8_t *)items, (size_t)itemSize * count);
  f.close();
}

int loadFile(const char *path, void *items, uint16_t itemSize, int max) {
  File f = LittleFS.open(path, "r");
  if (!f) return 0;
  FileHeader h;
  int n = 0;
  if (f.read((uint8_t *)&h, sizeof h) == sizeof h && h.magic == FILE_MAGIC && h.itemSize == itemSize) {
    n = min((int)h.count, max);
    n = f.read((uint8_t *)items, (size_t)itemSize * n) / itemSize;
  }
  f.close();
  return n;
}

// Scratch space for the files, in PSRAM: only needed while saving or loading.
struct Scratch {
  MeshNode nodes[MAX_NODES];
  MeshMessage messages[MAX_MESSAGES];  // oldest first
};

Scratch *allocScratch() {
  void *p = heap_caps_malloc(sizeof(Scratch), MALLOC_CAP_SPIRAM);
  return (Scratch *)(p ? p : malloc(sizeof(Scratch)));
}

void saveAll() {
  dirty = false;
  if (!storageOk) return;
  Scratch *s = allocScratch();
  if (!s) return;
  for (int i = 0; i < nodeCount; i++) s->nodes[i] = nodes[i].n;
  saveFile(NODES_FILE, s->nodes, sizeof(MeshNode), nodeCount);
  for (int i = 0; i < messageCount; i++) s->messages[i] = meshMessageAt(messageCount - 1 - i);
  saveFile(MESSAGES_FILE, s->messages, sizeof(MeshMessage), messageCount);
  free(s);
}

void loadAll() {
  Scratch *s = allocScratch();
  if (!s) return;
  int n = loadFile(NODES_FILE, s->nodes, sizeof(MeshNode), MAX_NODES);
  for (int i = 0; i < n; i++) {
    memset(&nodes[i], 0, sizeof nodes[i]);
    nodes[i].n = s->nodes[i];
    nodes[i].n.heardMs = 0;
  }
  nodeCount = n;
  int m = loadFile(MESSAGES_FILE, s->messages, sizeof(MeshMessage), MAX_MESSAGES);
  for (int i = 0; i < m; i++) {
    messages[i] = s->messages[i];
    messages[i].atMs = 0;
    if (messages[i].status == MsgStatus::Queued) messages[i].status = MsgStatus::Failed;
  }
  messageCount = m;
  messageHead = m % MAX_MESSAGES;
  free(s);
  dirty = false;
  Serial.printf("Mesh:    %d nodes, %d messages loaded\n", n, m);
}

// Channels live in NVS "mesh" as "chset" (mt::ChannelSettings[]) and "okmqtt".
// Firmware before channel sets kept just the primary as "chname" / "psk".
void saveChannels() {
  mt::ChannelSettings list[mt::MAX_CHANNELS];
  for (int i = 0; i < channelCount; i++) list[i] = channels[i].s;
  Preferences prefs;
  prefs.begin("mesh", false);
  prefs.putBytes("chset", list, channelCount * sizeof(mt::ChannelSettings));
  prefs.putBool("okmqtt", okToMqtt);
  prefs.end();
}

void loadChannels(Preferences &prefs) {
  memset(channels, 0, sizeof channels);
  size_t n = prefs.getBytesLength("chset");
  if (n && n % sizeof(mt::ChannelSettings) == 0 && n <= sizeof(mt::ChannelSettings) * mt::MAX_CHANNELS) {
    mt::ChannelSettings list[mt::MAX_CHANNELS];
    prefs.getBytes("chset", list, n);
    channelCount = n / sizeof(mt::ChannelSettings);
    for (int i = 0; i < channelCount; i++) channels[i].s = list[i];
  } else {
    channelCount = 1;
    mt::ChannelSettings &p = channels[0].s;
    strlcpy(p.name, prefs.getString("chname", "").c_str(), sizeof p.name);
    size_t k = prefs.getBytesLength("psk");
    if (k > 0 && k <= sizeof p.psk) p.pskLen = prefs.getBytes("psk", p.psk, sizeof p.psk);
    else p.psk[0] = 1, p.pskLen = 1;  // Meshtastic's default key
  }
  okToMqtt = prefs.getBool("okmqtt", false);
}

void loadIdentity() {
  esp_efuse_mac_get_default(mac);
  ourNum = (uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5];
  Preferences prefs;
  prefs.begin("mesh", true);
  String l = prefs.getString("long", ""), s = prefs.getString("short", "");
  loadChannels(prefs);
  prefs.end();
  if (l.length()) strlcpy(longName, l.c_str(), sizeof longName);
  else snprintf(longName, sizeof longName, "meshthingy %04lx", (unsigned long)(ourNum & 0xFFFF));
  if (s.length()) strlcpy(shortName, s.c_str(), sizeof shortName);
  else snprintf(shortName, sizeof shortName, "%04lx", (unsigned long)(ourNum & 0xFFFF));
}

// Channels, and the LoRa settings the link carries; the caller applies them.
void importChannelSet(const mt::ChannelSet &cs) {
  memset(channels, 0, sizeof channels);
  channelCount = cs.count;
  for (int i = 0; i < cs.count; i++) channels[i].s = cs.channels[i];
  okToMqtt = cs.okToMqtt;
  if (cs.hasLora) {
    int r = mt::regionByCode(cs.region), p = mt::presetByCode(cs.preset);
    if (r > 0) settings.region = r;
    if (p >= 0) settings.preset = p;
    settings.freqSlot = cs.slot;
    if (cs.hopLimit >= 1 && cs.hopLimit <= 7) settings.hopLimit = cs.hopLimit;
  }
  saveChannels();
}

// owner.h (optional, see owner.example.h): once per OWNER_VERSION, and after Settings > Reset all.
void applyOwnerDefaults() {
#ifdef OWNER_VERSION
  if (settings.ownerVersion >= OWNER_VERSION) return;
#ifdef OWNER_CHANNEL_URL
  mt::ChannelSet cs;
  if (mt::channelSetFromUrl(OWNER_CHANNEL_URL, cs)) importChannelSet(cs);
#endif
#ifdef OWNER_TZ_MINUTES
  if (settings.tzMinutes == 0) settings.tzMinutes = OWNER_TZ_MINUTES;
#endif
#ifdef OWNER_BDAY_MONTH
  settings.bdayMonth = OWNER_BDAY_MONTH;
  settings.bdayDay = OWNER_BDAY_DAY;
#endif
  settings.ownerVersion = OWNER_VERSION;
  settingsSave();
  Serial.printf("Mesh:    owner defaults v%d applied\n", OWNER_VERSION);
#endif
}

}  // namespace

// ---- public ----

void meshBegin() {
#if STATION
  size_t bytes = sizeof(NodeEntry) * MAX_NODES;
  nodes = (NodeEntry *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
  if (!nodes) nodes = (NodeEntry *)malloc(bytes);
  if (!nodes) {
    Serial.println("Mesh:    no memory for the node list, mesh off");
    return;
  }
#endif
  loadIdentity();
  storageOk = LittleFS.begin(true);  // formats the partition on first use
  trafficBegin();
  if (storageOk) loadAll();
  else Serial.println("Mesh:    no LittleFS, nodes and messages won't be kept");
  Serial.printf("Mesh:    node !%08lx \"%s\" (%s)\n", (unsigned long)ourNum, longName, shortName);
  meshApplySettings();
}

void meshApplySettings() {
  if (sending) txFinished(false);
  for (TxItem &t : txq) {
    if (t.used && t.relay) trafficFate(t.from, t.id, Fate::Dropped);
    t.used = false;
  }
  active = false;
  radioFailed = false;
  applyOwnerDefaults();
  if (!settings.meshOn || settings.region == 0 || settings.region >= mt::REGION_COUNT) {
    loraEnd();
    return;
  }
  region = &mt::REGIONS[settings.region];
  preset = &mt::usablePreset(*region, mt::PRESETS[settings.preset]);
  for (int i = 0; i < channelCount; i++) {
    Channel &c = channels[i];
    mt::keyFromPsk(c.s.psk, c.s.pskLen, c.key);
    c.hash = mt::channelHash(channelName(i), c.key);
  }
  frequency = mt::channelFrequency(*region, *preset, channelName(0), settings.freqSlot);
  txPower = min((int8_t)region->powerLimit, MAX_DBM);
  slotMs = mt::slotTimeMs(*preset);
  if (!loraBegin(frequency, preset->bwKHz, preset->sf, preset->cr, txPower)) {
    radioFailed = true;
    return;
  }
  active = true;
  uint32_t now = millis();
  nextNodeInfo = now + FIRST_NODEINFO_MS;
  nextPosition = now + FIRST_POSITION_MS;
  nextTelemetry = now + FIRST_TELEMETRY_MS;
  Serial.printf("Mesh:    %s %s, %.3f MHz (slot %u), hop limit %u\n", region->name, preset->name, frequency,
                settings.freqSlot, settings.hopLimit);
  for (int i = 0; i < channelCount; i++) Serial.printf("Mesh:    channel %d \"%s\" (hash %u)\n", i, channelName(i), channels[i].hash);
}

void meshService() {
  if (millis() < clockMs) clockWraps++;
  clockMs = millis();
  trafficService();
  if (!active) return;
  static uint8_t buf[mt::MAX_PACKET + 1];
  for (int i = 0; i < 4; i++) {  // a few events per call at most
    size_t len = 0;
    float snr = 0, rssi = 0;
    LoraEvent ev = loraPoll(buf, len, snr, rssi);
    if (ev == LoraEvent::None) break;
    if (ev == LoraEvent::Received) handlePacket(buf, len, snr, rssi);
    else if (ev == LoraEvent::Sent) txFinished(true);
    else if (sending) txFinished(false);
    else {
      stats.rxBad++;
      trafficBad();
    }
  }
  uint32_t now = millis();
  serviceRetries(now);
  transmitNext(now);
  if (due(nextNodeInfo, now)) {
    nextNodeInfo = now + NODEINFO_EVERY_MS;
    sendNodeInfo(MESH_BROADCAST, false, settings.hopLimit);
  }
  if (due(nextPosition, now)) {
    nextPosition = now + POSITION_EVERY_MS;
    sendPosition();
  }
  if (due(nextTelemetry, now)) {
    nextTelemetry = now + TELEMETRY_EVERY_MS;
    sendTelemetry();
  }
  if (dirty && due(saveAt, now)) saveAll();
}

uint32_t meshDueInMs() {
  if (!active) return UINT32_MAX;
  uint32_t now = millis(), soonest = UINT32_MAX;
  auto consider = [&](uint32_t at) {
    int32_t d = at - now;
    soonest = min(soonest, d <= 0 ? 0u : (uint32_t)d);
  };
  for (const TxItem &t : txq)
    if (t.used) consider(t.dueMs);
  consider(nextNodeInfo);
  if (settings.sharePos != SHARE_OFF) consider(nextPosition);
  consider(nextTelemetry);
  if (dirty) consider(saveAt);
  return soonest;
}

bool meshActive() { return active; }

void meshSave() {
  if (dirty) saveAll();
}

void meshAnnounce() {
  if (meshActive()) sendNodeInfo(MESH_BROADCAST, false, settings.hopLimit);
}

void meshHoldBroadcasts() {
  uint32_t later = millis() + 3600 * 1000UL;
  nextNodeInfo = nextPosition = nextTelemetry = later;
}

bool meshOwnPosition(double &lat, double &lng, float &altM, bool *manual) {
  if (settings.fixedPos) {
    if (!settings.fixedLat && !settings.fixedLon) return false;  // Fixed, but not set yet
    lat = settings.fixedLat / 1e7;
    lng = settings.fixedLon / 1e7;
    altM = settings.fixedAlt;
    if (manual) *manual = true;
    return true;
  }
  const Readings &r = sensorsRead();
  if (!r.gpsFix || r.fixAgeMs > GPS_FRESH_MS) return false;
  lat = r.lat;
  lng = r.lng;
  altM = r.altM;
  if (manual) *manual = false;
  return true;
}

void meshPositionChanged() {
  uint32_t soon = millis() + 5000;
  if (active && settings.sharePos != SHARE_OFF && (int32_t)(nextPosition - soon) > 0) nextPosition = soon;
}

bool meshSendPosition(double lat, double lng, float altM, bool fresh) {
  return meshActive() && sendPositionAt(lat, lng, altM, fresh ? unixNow() : 0);
}

void meshSendTelemetry() {
  if (meshActive()) sendTelemetry();
}

bool meshTxPending() {
  if (sending) return true;
  for (const TxItem &t : txq)
    if (t.used && !t.awaitingAck) return true;
  return false;
}

uint32_t meshNodeNum() { return ourNum; }
const char *meshLongName() { return longName; }
const char *meshShortName() { return shortName; }

void meshSetNames(const char *l, const char *s) {
  if (l && *l) strlcpy(longName, l, sizeof longName);
  if (s && *s) copyUtf8(shortName, sizeof shortName, (const uint8_t *)s, strlen(s));
  Preferences prefs;
  prefs.begin("mesh", false);
  prefs.putString("long", longName);
  prefs.putString("short", shortName);
  prefs.end();
  meshAnnounce();
  nextNodeInfo = millis() + 3000;  // tell the mesh
}

bool meshChannel(char *name, size_t nameLen, char *pskB64, size_t pskB64Len) {
  const mt::ChannelSettings &p = channels[0].s;
  strlcpy(name, p.name, nameLen);
  mt::base64Encode(p.psk, p.pskLen, pskB64, pskB64Len);
  return true;
}

bool meshSetChannel(const char *name, const char *pskB64) {
  mt::ChannelSettings &p = channels[0].s;
  if (strlen(name) >= sizeof p.name) return false;
  uint8_t bytes[33];
  int n = 1;
  bytes[0] = 1;  // blank: Meshtastic's default key
  if (*pskB64) n = mt::base64Decode(pskB64, bytes, sizeof bytes);
  if (n != 1 && n != 16 && n != 32) return false;
  if (!strcmp(p.name, name) && p.pskLen == n && !memcmp(p.psk, bytes, n)) return true;  // unchanged
  strlcpy(p.name, name, sizeof p.name);
  memcpy(p.psk, bytes, n);
  p.pskLen = n;
  saveChannels();
  meshApplySettings();  // the name may pick the frequency slot
  return true;
}

bool meshImportChannelUrl(const char *url) {
  mt::ChannelSet cs;
  if (!mt::channelSetFromUrl(url, cs)) return false;
  importChannelSet(cs);
  settingsSave();
  meshApplySettings();
  return true;
}

int meshChannelCount() { return channelCount; }
const char *meshChannelName(int i) { return i >= 0 && i < channelCount ? channelName(i) : "?"; }

bool meshSendText(const char *text, uint32_t to, int channel) {
  if (!active || !*text) return false;
  if (to != MESH_BROADCAST) {  // a direct message goes out on the channel we hear that node on
    const MeshNode *n = meshFindNode(to);
    channel = n && n->channel < channelCount ? n->channel : 0;
  }
  if (channel < 0 || channel >= channelCount) return false;
  size_t len = strlen(text);
  char trimmed[mt::TEXT_MAX + 1];
  copyUtf8(trimmed, sizeof trimmed, (const uint8_t *)text, len);
  uint32_t id;
  if (!sendData(to, mt::PORT_TEXT, (const uint8_t *)trimmed, strlen(trimmed), true, false, 0, settings.hopLimit,
                channel, 0, &id)) {
    return false;
  }
  MeshMessage &m = addMessage();
  m.from = ourNum;
  m.to = to;
  m.id = id;
  m.channel = channel;
  m.time = unixNow();
  m.atMs = millis() | 1;
  m.hops = 0;
  m.status = MsgStatus::Queued;
  strlcpy(m.text, trimmed, sizeof m.text);
  if (sentHook) sentHook(m);
  return true;
}

bool meshSendData(uint32_t to, int channel, uint32_t id, uint32_t port, const uint8_t *payload,
                  size_t len, bool wantResponse, uint32_t *idOut, bool wantAck) {
  if (!active || !payload || !len || len > mt::MAX_ENCRYPTED) return false;
  if (channel < 0 || channel >= channelCount) return false;
  uint32_t outId = 0;
  if (!sendData(to, port, payload, len, to != MESH_BROADCAST || wantAck, wantResponse, 0, settings.hopLimit,
                (uint8_t)channel, id, &outId, wantAck))
    return false;
  if (port == mt::PORT_TEXT) {  // the Mesh app and the console show text sends
    MeshMessage &m = addMessage();
    m.from = ourNum;
    m.to = to;
    m.id = outId;
    m.channel = channel;
    m.time = unixNow();
    m.atMs = millis() | 1;
    m.hops = 0;
    m.status = MsgStatus::Queued;
    copyUtf8(m.text, sizeof m.text, payload, len);
  }
  if (idOut) *idOut = outId;
  return true;
}

const mt::ChannelSettings *meshChannelSettingsAt(int i) {
  return i >= 0 && i < channelCount ? &channels[i].s : nullptr;
}

bool meshSetChannelAt(int i, const char *name, const uint8_t *psk, uint8_t pskLen) {
  if (i < 0 || i >= mt::MAX_CHANNELS || !name) return false;
  if (pskLen != 0 && pskLen != 16 && pskLen != 32) return false;
  if (strlen(name) >= sizeof channels[0].s.name) return false;
  if (i >= channelCount) {  // a new slot: keep the set contiguous with defaults in between
    for (int j = channelCount; j < i; j++) memset(&channels[j].s, 0, sizeof channels[j].s);
    channelCount = i + 1;
  }
  mt::ChannelSettings &p = channels[i].s;
  if (!strcmp(p.name, name) && p.pskLen == pskLen && (pskLen == 0 || !memcmp(p.psk, psk, pskLen)))
    return true;  // unchanged
  strlcpy(p.name, name, sizeof p.name);
  if (pskLen) memcpy(p.psk, psk, pskLen);
  p.pskLen = pskLen;
  saveChannels();
  meshApplySettings();  // rebuild the keys and hashes (and the radio)
  return true;
}

void meshQueueStatus(uint8_t *free, uint8_t *maxlen, uint32_t *oldestId) {
  int used = 0, oldest = -1;
  for (int i = 0; i < TX_SLOTS; i++)
    if (txq[i].used) {
      used++;
      if (oldest < 0 || txq[i].dueMs < txq[oldest].dueMs) oldest = i;
    }
  if (free) *free = (uint8_t)(TX_SLOTS - used);
  if (maxlen) *maxlen = (uint8_t)TX_SLOTS;
  if (oldestId) *oldestId = oldest >= 0 ? txq[oldest].id : 0;
}

bool meshOkToMqtt() { return okToMqtt; }

int meshNodeCount() { return nodeCount; }
const MeshNode &meshNodeAt(int i) { return nodes[i].n; }
const MeshNodeExtra &meshNodeExtraAt(int i) { return nodes[i].x; }

uint32_t meshRoleCode() {
  return settings.meshRole == ROLE_ROUTER ? 2 : settings.meshRole == ROLE_ROUTER_LATE ? 11 : 0;
}

const MeshNode *meshFindNode(uint32_t num) {
  NodeEntry *e = findEntry(num);
  return e ? &e->n : nullptr;
}

const MeshNode *meshFindNodeByName(const char *name) {
  if (name[0] == '!') {
    uint32_t num = strtoul(name + 1, nullptr, 16);
    return meshFindNode(num);
  }
  for (int i = 0; i < nodeCount; i++)
    if (nodes[i].n.hasUser && !strcasecmp(nodes[i].n.shortName, name)) return &nodes[i].n;
  return nullptr;
}

const char *meshNodeName(uint32_t num, char *buf, size_t len) {
  if (num == ourNum) strlcpy(buf, "You", len);
  else if (num == MESH_BROADCAST) strlcpy(buf, "All", len);
  else {
    const MeshNode *n = meshFindNode(num);
    if (n && n->hasUser) strlcpy(buf, n->shortName, len);
    else snprintf(buf, len, "!%04lx", (unsigned long)(num & 0xFFFF));
  }
  return buf;
}

int meshMessageCount() { return messageCount; }

const MeshMessage &meshMessageAt(int i) {
  return messages[(messageHead - 1 - i + 2 * MAX_MESSAGES) % MAX_MESSAGES];
}

int meshUnread() {
  int n = 0;
  for (int i = 0; i < messageCount; i++) n += messages[i].unread;
  return n;
}

void meshMarkRead(int i) {
  MeshMessage &m = const_cast<MeshMessage &>(meshMessageAt(i));
  if (m.unread) {
    m.unread = false;
    markDirty();
  }
}

void meshMarkAllRead() {
  for (int i = 0; i < messageCount; i++) meshMarkRead(i);
}

bool meshTakeAlert(MeshMessage &out) {
  if (!alertPending) return false;
  alertPending = false;
  out = alert;
  return true;
}

void meshOnMessage(void (*hook)(const MeshMessage &m)) {
  for (int i = 0; i < 3; i++)
    if (!messageHooks[i]) {
      messageHooks[i] = hook;
      return;
    }
}

void meshOnStatus(void (*hook)(uint32_t id, MsgStatus s)) { statusHook = hook; }
void meshOnSent(void (*hook)(const MeshMessage &m)) { sentHook = hook; }

void meshOnRouting(void (*hook)(const mt::Header &, const mt::Data &, float snr, uint8_t channel)) {
  routingHook = hook;
}

const MeshStats &meshStats() {
  stats.airUtilTx = airPercent(txAir);
  stats.chUtil = airPercent(rxAir) + stats.airUtilTx;
  return stats;
}

const char *meshStatus() {
  if (!settings.meshOn) return "Off";
  if (settings.region == 0) return "Choose a region";
  if (radioFailed) return "Radio error";
  if (loraTransmitting()) return "Sending";
  return "Listening";
}

float meshFrequency() { return active ? frequency : 0; }
const char *meshPresetName() { return preset->name; }
const char *meshRegionName() { return region->name; }
int8_t meshTxPower() { return txPower; }
