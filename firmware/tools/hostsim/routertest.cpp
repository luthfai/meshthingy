// Runs the real mesh router (src/mesh/mesh.cpp) against a fake radio: packets
// from other nodes are built the way stock Meshtastic builds them (meshproto),
// and what the router transmits is decoded and checked.
#include <Arduino.h>
#include <LittleFS.h>
#include <deque>
#include <vector>
#include "clock.h"
#include "mesh.h"
#include "meshproto.h"
#include "owner.example.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "../../src/mesh/lora.h"
#include "traffic.h"

// ---- environment ----

static uint32_t now = 1000;
SerialStub Serial;
LittleFSFS LittleFS;
uint32_t millis() { return now; }
void delay(uint32_t ms) { now += ms; }
long random(long lo, long hi) { return lo + rand() % (hi - lo); }
uint32_t esp_random() { return (uint32_t)rand() << 16 ^ rand(); }
int esp_efuse_mac_get_default(uint8_t *mac) {
  const uint8_t m[6] = {0x24, 0x0A, 0xAB, 0xCD, 0x12, 0x34};
  memcpy(mac, m, 6);
  return 0;
}
static bool clockSet = false;
bool clockValid() { return clockSet; }
static uint32_t meshClock = 0;  // the last time clockSetFromMesh() was given
void clockSetFromMesh(uint32_t t) { meshClock = t; }
static Readings readings;
const Readings &sensorsRead() { return readings; }
static BatteryInfo batt = {3.9f, 3.9f, 64, false, ChargeState::Battery};
const BatteryInfo &battery() { return batt; }

// ---- fake radio ----

struct Packet {
  std::vector<uint8_t> bytes;
  float snr;
};
static std::deque<Packet> air;  // waiting to be "received"
static std::vector<std::vector<uint8_t>> sent;
static bool txBusy = false;

bool loraBegin(float, float, uint8_t, uint8_t, int8_t) { return true; }
void loraEnd() {}
bool loraReady() { return true; }
void loraStartReceive() {}
LoraEvent loraPoll(uint8_t *buf, size_t &len, float &snr, float &rssi) {
  if (txBusy) {
    txBusy = false;
    return LoraEvent::Sent;
  }
  if (air.empty()) return LoraEvent::None;
  Packet p = air.front();
  air.pop_front();
  memcpy(buf, p.bytes.data(), p.bytes.size());
  len = p.bytes.size();
  snr = p.snr;
  rssi = -100;
  return LoraEvent::Received;
}
bool loraChannelFree() { return true; }
bool loraTransmit(const uint8_t *buf, size_t len) {
  sent.emplace_back(buf, buf + len);
  txBusy = true;
  return true;
}
bool loraTransmitting() { return txBusy; }
uint32_t loraAirtimeMs(size_t) { return 400; }
static LoraDiag diagStub = {};
const LoraDiag &loraDiag() { return diagStub; }

// ---- helpers ----

static int failures = 0;
#define CHECK(cond, ...)                 \
  do {                                   \
    bool pass_ = (cond); /* once: some conditions consume */ \
    printf(pass_ ? "ok    " : "FAIL  ");  \
    if (!pass_) failures++;              \
    printf(__VA_ARGS__);                 \
    printf("\n");                        \
  } while (0)

static mt::Key key;
static const uint32_t US = 0xABCD1234, ALICE = 0x11112222, BOB = 0x33334444, CAROL = 0x55556666;

static std::vector<uint8_t> packet(uint32_t from, uint32_t to, uint32_t id, uint8_t hopLimit, uint8_t hopStart,
                                   bool wantAck, uint32_t port, const void *payload, size_t len,
                                   uint32_t requestId = 0, bool wantResponse = false, uint8_t channel = 8,
                                   uint8_t nextHop = 0, uint8_t relay = 0, const mt::Key *k = &key) {
  uint8_t buf[256];
  mt::Header h = {to, from, id, hopLimit, hopStart, wantAck, false, channel, nextHop, relay ? relay : (uint8_t)from};
  mt::headerWrite(h, buf);
  mt::Data d = {};
  d.port = port;
  d.payload = (const uint8_t *)payload;
  d.payloadLen = len;
  d.requestId = requestId;
  d.wantResponse = wantResponse;
  d.hasBitfield = true;
  d.bitfield = wantResponse ? 2 : 0;
  size_t n = mt::dataEncode(d, buf + 16, 239);
  mt::crypt(*k, from, id, buf + 16, n);
  return std::vector<uint8_t>(buf, buf + 16 + n);
}

static std::vector<uint8_t> text(uint32_t from, uint32_t to, uint32_t id, const char *s, uint8_t hopLimit = 3,
                                 uint8_t hopStart = 3, bool wantAck = false) {
  return packet(from, to, id, hopLimit, hopStart, wantAck, mt::PORT_TEXT, s, strlen(s));
}

static void hear(const std::vector<uint8_t> &p, float snr = 5) { air.push_back({p, snr}); }

static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    now += 10;
    meshService();
  }
}

struct Decoded {
  mt::Header h;
  mt::Data d;
  uint8_t plain[256];
  bool ok;
};

static Decoded decode(const std::vector<uint8_t> &p, const mt::Key &k = key) {
  Decoded r = {};
  mt::headerRead(p.data(), r.h);
  size_t n = p.size() - 16;
  memcpy(r.plain, p.data() + 16, n);
  mt::crypt(k, r.h.from, r.h.id, r.plain, n);
  r.ok = mt::dataDecode(r.plain, n, r.d);
  return r;
}

static int countSent(uint32_t from, uint32_t id) {
  int n = 0;
  for (auto &p : sent) {
    mt::Header h;
    mt::headerRead(p.data(), h);
    n += h.from == from && h.id == id;
  }
  return n;
}

static const std::vector<uint8_t> *lastSent(uint32_t port, uint32_t to) {
  for (auto it = sent.rbegin(); it != sent.rend(); ++it) {
    Decoded d = decode(*it);
    if (d.h.from == US && d.ok && d.d.port == port && d.h.to == to) return &*it;
  }
  return nullptr;
}

int main() {
  srand(1);
  const uint8_t one = 1;
  mt::keyFromPsk(&one, 1, key);
  settingsReset();
  settings.ownerVersion = 255;  // the owner.h channel set is tested at the end; start on US LongFast
  for (int i = 0; i < mt::REGION_COUNT; i++)
    if (!strcmp(mt::REGIONS[i].name, "US")) settings.region = i;
  meshBegin();
  CHECK(meshActive() && meshNodeNum() == US, "radio up as !%08x", meshNodeNum());

  // Boot announcement
  run(16000);
  const auto *info = lastSent(mt::PORT_NODEINFO, MESH_BROADCAST);
  CHECK(info, "node info broadcast ~15 s after start");
  if (info) {
    Decoded d = decode(*info);
    mt::User u;
    mt::userDecode(d.d.payload, d.d.payloadLen, u);
    CHECK(!strcmp(u.longName, "meshthingy 1234") && !strcmp(u.shortName, "1234") && !strcmp(u.id, "!abcd1234") &&
              u.hwModel == 255,
          "  as \"%s\" (%s) %s", u.longName, u.shortName, u.id);
    CHECK(d.h.hopLimit == 3 && d.h.hopStart == 3 && d.h.channel == 8 && d.h.relayNode == 0x34 && !d.h.wantAck,
          "  hop 3/3, channel hash 8, relay byte 0x34, no ACK wanted");
  }

  // A broadcast text from Alice, whom we haven't met
  sent.clear();
  hear(text(ALICE, MESH_BROADCAST, 0x1001, "hello mesh"), 5);
  run(20);
  CHECK(meshMessageCount() == 1 && !strcmp(meshMessageAt(0).text, "hello mesh") && meshMessageAt(0).from == ALICE,
        "broadcast text stored");
  MeshMessage alert;
  CHECK(meshTakeAlert(alert) && alert.id == 0x1001, "  and alerts");
  run(3000);
  int relays = countSent(ALICE, 0x1001);
  CHECK(relays == 1, "  relayed once (%d)", relays);
  for (auto &p : sent) {
    mt::Header h;
    mt::headerRead(p.data(), h);
    if (h.from != ALICE) continue;
    auto orig = text(ALICE, MESH_BROADCAST, 0x1001, "hello mesh");
    CHECK(h.hopLimit == 2 && h.hopStart == 3 && h.relayNode == 0x34 && h.nextHop == 0 &&
              !memcmp(p.data() + 16, orig.data() + 16, p.size() - 16),
          "  relay: hop limit 2, hop start kept, relay byte ours, payload untouched");
  }
  const auto *ask = lastSent(mt::PORT_NODEINFO, ALICE);
  CHECK(ask && decode(*ask).d.wantResponse, "  asked Alice for her node info (want_response)");

  // Alice's node info
  mt::User au = {};
  strcpy(au.id, "!11112222");
  strcpy(au.longName, "Alice phone");
  strcpy(au.shortName, "ALC");
  au.hwModel = 43;
  uint8_t ub[96], mac[6] = {};
  size_t un = mt::userEncode(au, mac, ub, sizeof ub);
  hear(packet(ALICE, MESH_BROADCAST, 0x1002, 3, 3, false, mt::PORT_NODEINFO, ub, un));
  run(20);
  const MeshNode *a = meshFindNodeByName("alc");
  CHECK(a && a->num == ALICE && !strcmp(a->longName, "Alice phone") && a->hops == 0, "node info stored, found by short name");

  // The same packet relayed by Carol before our relay goes out: cancel ours
  sent.clear();
  hear(text(BOB, MESH_BROADCAST, 0x2001, "dupe test"), 8);  // high SNR: we'd wait longer
  run(20);
  hear(text(BOB, MESH_BROADCAST, 0x2001, "dupe test", 2, 3));
  run(5000);
  CHECK(countSent(BOB, 0x2001) == 0, "relay cancelled after hearing someone else relay it");
  CHECK(meshMessageCount() == 2, "  and the copy wasn't stored twice");

  // A direct message to us that wants an ACK, one hop away
  sent.clear();
  hear(text(ALICE, US, 0x3001, "hi you", 2, 3, true));
  run(3000);
  const auto *ack = lastSent(mt::PORT_ROUTING, ALICE);
  CHECK(ack != nullptr, "ACK sent for a direct message");
  if (ack) {
    Decoded d = decode(*ack);
    uint32_t reason = 9;
    mt::routingDecode(d.d.payload, d.d.payloadLen, reason);
    CHECK(d.d.requestId == 0x3001 && reason == 0 && d.h.hopLimit == 3 && !d.h.wantAck,
          "  request_id 0x3001, error NONE, hop limit %d (1 hop used + 2)", d.h.hopLimit);
  }
  CHECK(countSent(ALICE, 0x3001) == 0, "  direct messages to us aren't relayed");
  CHECK(meshTakeAlert(alert) && alert.to == US, "  alerts");

  // Direct from a neighbour (no hops used): reply with 2 hops
  sent.clear();
  hear(text(ALICE, US, 0x3002, "close by", 3, 3, true));
  run(3000);
  ack = lastSent(mt::PORT_ROUTING, ALICE);
  CHECK(ack && decode(*ack).h.hopLimit == 2, "ACK to a neighbour uses 2 hops");

  // Our direct message, ACKed
  sent.clear();
  CHECK(meshSendText("ping", ALICE), "send a direct message");
  run(1000);
  const auto *dm = lastSent(mt::PORT_TEXT, ALICE);
  CHECK(dm && decode(*dm).h.wantAck && meshMessageAt(0).status == MsgStatus::Sent, "  sent with want_ack, status Sent");
  uint32_t dmId = dm ? decode(*dm).h.id : 0;
  uint8_t ackBody[4];
  size_t an = mt::routingAckEncode(ackBody, sizeof ackBody);
  hear(packet(ALICE, US, 0x3003, 3, 3, false, mt::PORT_ROUTING, ackBody, an, dmId));
  run(30000);
  CHECK(meshMessageAt(0).status == MsgStatus::Delivered, "  ACK received: Delivered");
  CHECK(countSent(US, dmId) == 1, "  and no retries (%d sends)", countSent(US, dmId));

  // Our direct message, never answered
  sent.clear();
  meshSendText("anyone?", CAROL);
  run(60000);
  uint32_t lostId = meshMessageAt(0).id;
  CHECK(countSent(US, lostId) == 3, "unanswered direct message sent 3 times (%d)", countSent(US, lostId));
  CHECK(meshMessageAt(0).status == MsgStatus::Failed, "  then marked not delivered");

  // Our broadcast, heard relayed back: implicit ACK
  sent.clear();
  meshSendText("to all", MESH_BROADCAST);
  run(1000);
  uint32_t bcId = meshMessageAt(0).id;
  CHECK(countSent(US, bcId) == 1 && !decode(sent.back()).h.wantAck, "broadcast sent once, no ACK wanted");
  std::vector<uint8_t> echo = sent.back();
  echo[12] = (echo[12] & ~7) | 2;  // a neighbour's relay: hop limit 2
  echo[15] = 0x66;
  uint32_t echoesBefore = meshStats().echoes;
  hear(echo);
  run(20);
  CHECK(meshMessageAt(0).status == MsgStatus::Relayed, "  heard a neighbour relay it: Relayed");
  CHECK(meshStats().echoes == echoesBefore + 1, "  counted as an echo (proof our TX is heard)");

  // Packets we can't decode are still relayed; next_hop is respected
  sent.clear();
  hear(packet(BOB, MESH_BROADCAST, 0x4001, 3, 3, false, mt::PORT_TEXT, "x", 1, 0, false, 99));
  hear(packet(BOB, CAROL, 0x4002, 3, 3, false, mt::PORT_TEXT, "y", 1, 0, false, 8, 0x77));
  hear(packet(BOB, CAROL, 0x4003, 3, 3, false, mt::PORT_TEXT, "z", 1, 0, false, 8, 0x34));
  run(10000);
  CHECK(countSent(BOB, 0x4001) == 1, "other channel's packet: relayed without decoding");
  CHECK(countSent(BOB, 0x4002) == 0, "next_hop set to another node: not relayed");
  CHECK(countSent(BOB, 0x4003) == 1, "next_hop set to us: relayed");
  CHECK(meshStats().rxOther >= 1, "  counted as not ours (%u)", meshStats().rxOther);

  // Last hop: nothing left to relay
  sent.clear();
  hear(text(CAROL, MESH_BROADCAST, 0x5001, "far away", 0, 3));
  run(5000);
  CHECK(countSent(CAROL, 0x5001) == 0, "hop limit 0: not relayed");
  const MeshNode *c = meshFindNode(CAROL);
  CHECK(c && c->hops == 3, "  Carol is 3 hops away");

  // A node info request to us: answered once, not again within 12 h
  sent.clear();
  hear(packet(BOB, US, 0x6001, 3, 3, false, mt::PORT_NODEINFO, ub, un, 0, true));
  run(3000);
  hear(packet(BOB, US, 0x6002, 3, 3, false, mt::PORT_NODEINFO, ub, un, 0, true));
  run(3000);
  int replies = 0;
  for (auto &p : sent) {
    Decoded d = decode(p);
    replies += d.h.from == US && d.ok && d.d.port == mt::PORT_NODEINFO && d.h.to == BOB;
  }
  CHECK(replies == 1, "node info request answered once (%d)", replies);

  // ---- the Taiwan community's channel set (owner.example.h) ----
  CHECK(meshImportChannelUrl(OWNER_CHANNEL_URL) && meshChannelCount() == 4, "import the Taiwan channel link: 4 channels");
  CHECK(!strcmp(mt::REGIONS[settings.region].name, "TW") && !strcmp(mt::PRESETS[settings.preset].name, "MediumFast") &&
            settings.freqSlot == 1 && settings.hopLimit == 3,
        "  now TW, MediumFast, slot 1, hop limit 3");
  CHECK(fabsf(meshFrequency() - 920.125f) < 0.001f, "  radio at %.3f MHz", meshFrequency());
  CHECK(!strcmp(meshChannelName(0), "MediumFast") && !strcmp(meshChannelName(1), "MeshTW") &&
            !strcmp(meshChannelName(3), "Emergency!"),
        "  channels MediumFast, MeshTW, SignalTest, Emergency!");
  mt::ChannelSet cs;
  mt::channelSetFromUrl(OWNER_CHANNEL_URL, cs);
  mt::Key mfKey, twKey, stKey;
  mt::keyFromPsk(cs.channels[0].psk, cs.channels[0].pskLen, mfKey);
  mt::keyFromPsk(cs.channels[1].psk, cs.channels[1].pskLen, twKey);
  mt::keyFromPsk(cs.channels[2].psk, cs.channels[2].pskLen, stKey);
  const uint32_t DAVE = 0x77778888;
  const char *hi = "hello MeshTW";

  {
    sent.clear();
    hear(text(0x12340001, MESH_BROADCAST, 0x6101, "new here"));
    run(3000);
    bool asked = false;
    for (auto &p : sent) asked |= decode(p).h.from == US && decode(p).h.to == 0x12340001;
    CHECK(!asked, "asks for names are 10 minutes apart, whoever turns up");
  }
  run(601000);
  sent.clear();
  hear(packet(DAVE, MESH_BROADCAST, 0x7001, 3, 3, false, mt::PORT_TEXT, hi, strlen(hi), 0, false, 250, 0, 0, &twKey));
  run(20);
  CHECK(meshMessageAt(0).id == 0x7001 && meshMessageAt(0).channel == 1 && !strcmp(meshMessageAt(0).text, hi),
        "MeshTW message (hash 250, its own key) stored on channel 1");
  run(3000);
  const std::vector<uint8_t> *askDave = nullptr;
  for (auto &p : sent) {
    mt::Header h;
    mt::headerRead(p.data(), h);
    if (h.from == US && h.to == DAVE) askDave = &p;
  }
  CHECK(askDave && decode(*askDave, twKey).ok && decode(*askDave, twKey).h.channel == 250,
        "  asked Dave for his node info on MeshTW");

  hear(packet(DAVE, MESH_BROADCAST, 0x7002, 3, 3, false, mt::PORT_TEXT, "on primary", 10, 0, false, 31, 0, 0, &mfKey));
  run(20);
  CHECK(meshMessageAt(0).id == 0x7002 && meshMessageAt(0).channel == 0, "MediumFast message (hash 31) on channel 0");

  sent.clear();
  hear(packet(DAVE, US, 0x7003, 3, 3, true, mt::PORT_TEXT, "dm", 2, 0, false, 250, 0, 0, &twKey));
  run(3000);
  const std::vector<uint8_t> *twAck = nullptr;
  for (auto &p : sent) {
    Decoded d = decode(p, twKey);
    if (d.ok && d.d.port == mt::PORT_ROUTING && d.d.requestId == 0x7003) twAck = &p;
  }
  CHECK(twAck && decode(*twAck, twKey).h.channel == 250, "a DM on MeshTW is ACKed on MeshTW");

  sent.clear();
  CHECK(meshSendText("signal check", MESH_BROADCAST, 2), "send to everyone on SignalTest");
  run(1000);
  CHECK(!sent.empty() && decode(sent.back(), stKey).ok && decode(sent.back(), stKey).h.channel == 92,
        "  hash 92, SignalTest's key");
  sent.clear();
  meshSendText("hi Dave", DAVE);
  run(1000);
  CHECK(!sent.empty() && decode(sent.back(), twKey).ok && decode(sent.back(), twKey).h.channel == 250,
        "a DM to Dave goes out on MeshTW, where we hear him");

  // A stationary node without a GPS: the fixed position goes out on the
  // primary at its precision (15 in Taiwan), marked manual.
  settings.sharePos = SHARE_APPROX;
  settings.fixedPos = true;
  settings.fixedLat = 250330000;   // 25.0330
  settings.fixedLon = 1215654000;  // 121.5654
  settings.fixedAlt = 40;
  double myLat, myLng;
  float myAlt;
  bool manual = false;
  CHECK(meshOwnPosition(myLat, myLng, myAlt, &manual) && manual && fabs(myLat - 25.033) < 1e-6,
        "fixed position is our position");
  sent.clear();
  meshPositionChanged();
  run(8000);
  const std::vector<uint8_t> *pos = nullptr;
  for (auto &p : sent) {
    Decoded d = decode(p, mfKey);
    if (d.ok && d.h.from == US && d.d.port == mt::PORT_POSITION) pos = &p;
  }
  mt::Position fp = {};
  if (pos) {
    Decoded d = decode(*pos, mfKey);
    mt::positionDecode(d.d.payload, d.d.payloadLen, fp);
  }
  CHECK(pos && decode(*pos, mfKey).h.channel == 31 && decode(*pos, mfKey).h.to == MESH_BROADCAST,
        "  broadcast a few seconds after it was set, on the primary");
  CHECK(fp.precision == 15 && fp.source == 1 && fp.lat == mt::truncateCoord(250330000, 15) &&
            fp.lon == mt::truncateCoord(1215654000, 15) && !fp.hasAlt,
        "  precision %u (the channel's), source %u (manual), %.4f, %.4f", fp.precision, fp.source, fp.lat / 1e7,
        fp.lon / 1e7);
  {
    Decoded d = decode(*pos, mfKey);
    CHECK(pos && d.d.hasBitfield && (d.d.bitfield & 1), "  ok_to_mqtt set (so gateways put it on the map)");
  }
  settings.fixedLat = settings.fixedLon = 0;
  CHECK(!meshOwnPosition(myLat, myLng, myAlt), "Fixed but not set, no GPS: no position");
  settings.fixedPos = false;

  // The clock from the mesh: a GPS node's position on the primary sets it; a
  // manual one doesn't, nor one on another channel.
  auto posFrom = [&](uint32_t id, uint32_t source, uint8_t hash, const mt::Key *k) {
    mt::Position p = {};
    p.hasLatLon = true;
    p.lat = 250000000;
    p.lon = 1215000000;
    p.time = 1766300000 + id;
    p.precision = 32;
    p.source = source;
    uint8_t b[64];
    size_t n = mt::positionEncode(p, b, sizeof b);
    hear(packet(DAVE, MESH_BROADCAST, id, 3, 3, false, mt::PORT_POSITION, b, n, 0, false, hash, 0, 0, k));
    run(20);
  };
  meshClock = 0;
  posFrom(0x7101, 1, 31, &mfKey);
  CHECK(meshClock == 0, "time from a manual (fixed) position: ignored");
  posFrom(0x7102, 2, 250, &twKey);
  CHECK(meshClock == 0, "time from a position on MeshTW: ignored");
  posFrom(0x7103, 2, 31, &mfKey);
  CHECK(meshClock == 1766300000 + 0x7103, "time from a GPS position on the primary: taken");

#if STATION
  // ---- the station build: roles, and the records behind its web page ----
  auto logged = [](uint32_t id) -> const PacketLog * {
    for (int i = 0; i < trafficLogCount(); i++)
      if (trafficLogAt(i).id == id) return &trafficLogAt(i);
    return nullptr;
  };
  auto mf = [&](uint32_t from, uint32_t to, uint32_t id, uint8_t left, uint8_t start, uint8_t nextHop = 0, uint8_t relay = 0) {
    return packet(from, to, id, left, start, false, mt::PORT_TEXT, "r", 1, 0, false, 31, nextHop, relay, &mfKey);
  };
  run(60000);
  settings.meshRole = ROLE_CLIENT;
  TrafficBucket b0 = trafficNow();
  hear(mf(DAVE, MESH_BROADCAST, 0x8001, 3, 3));
  run(20);
  CHECK(logged(0x8001) && logged(0x8001)->fate == Fate::Pending && logged(0x8001)->port == mt::PORT_TEXT &&
            logged(0x8001)->channel == 0, "packet log: pending, text, primary channel");
  run(10000);
  CHECK(logged(0x8001)->fate == Fate::Relayed, "  then relayed");
  hear(mf(DAVE, MESH_BROADCAST, 0x8002, 3, 3));
  run(20);
  hear(mf(DAVE, MESH_BROADCAST, 0x8002, 2, 3, 0, 0x5A));
  run(10000);
  CHECK(countSent(DAVE, 0x8002) == 0 && logged(0x8002)->fate == Fate::Covered && logged(0x8002)->copies == 2,
        "client: repeated by someone else first = covered, 2 copies");
  hear(mf(DAVE, MESH_BROADCAST, 0x8003, 0, 3, 0, 0x5A));
  hear(mf(DAVE, CAROL, 0x8004, 2, 3, 0x77, 0x5A));
  hear(mf(DAVE, US, 0x8005, 2, 3, 0, 0x5A));
  hear(packet(DAVE, MESH_BROADCAST, 0x8006, 0, 3, false, mt::PORT_TEXT, "x", 1, 0, false, 99, 0, 0x5A));
  run(3000);
  CHECK(logged(0x8003)->fate == Fate::LastHop && logged(0x8004)->fate == Fate::Elsewhere &&
            logged(0x8005)->fate == Fate::ForUs, "last hop, elsewhere, for us");
  CHECK(logged(0x8006)->port == TRAFFIC_ENCRYPTED && logged(0x8006)->channel == -1, "no key for it: encrypted");
  TrafficBucket b1 = trafficNow();
  CHECK(b1.rx - b0.rx == 7 && b1.dupes - b0.dupes == 1 && b1.covered - b0.covered == 1 && b1.relayed - b0.relayed == 1,
        "bucket: 7 heard, 1 repeat, 1 covered, 1 relayed");
  const Neighbour *relay = nullptr, *dave = nullptr;
  for (int i = 0; i < trafficNeighbourCount(); i++) {
    if (trafficNeighbourAt(i).low == 0x5A) relay = &trafficNeighbourAt(i);
    if (trafficNeighbourAt(i).num == DAVE) dave = &trafficNeighbourAt(i);
  }
  CHECK(relay && relay->heard == 5 && !relay->num, "neighbour ..5a: 5 packets, number unknown");
  CHECK(dave && dave->low == 0x88, "Dave heard directly: neighbour with his full number");
  sent.clear();
  meshSendText("echo me", MESH_BROADCAST);
  run(1000);
  std::vector<uint8_t> back = sent.back();
  back[12] = (back[12] & ~7) | 5;
  back[15] = 0x5A;
  uint32_t echoes0 = relay->echoes;
  hear(back);
  run(20);
  CHECK(relay->echoes == echoes0 + 1, "  it repeated our packet: it hears us");

  // Roles, as stock
  settings.meshRole = ROLE_ROUTER;
  sent.clear();
  hear(mf(DAVE, MESH_BROADCAST, 0x8101, 3, 3), 10);
  uint32_t t0 = now;
  while (!countSent(DAVE, 0x8101) && now - t0 < 20000) run(10);
  CHECK(now - t0 <= 16 * 28 + 100, "router: relays ahead of the clients' window (%u ms)", now - t0);
  sent.clear();
  hear(mf(DAVE, MESH_BROADCAST, 0x8102, 3, 3), 10);
  hear(mf(DAVE, MESH_BROADCAST, 0x8102, 2, 3, 0, 0x5A), 10);
  run(10000);
  CHECK(countSent(DAVE, 0x8102) == 1, "router: relays even if someone else did (%d sends)", countSent(DAVE, 0x8102));
  settings.meshRole = ROLE_ROUTER_LATE;
  sent.clear();
  hear(mf(DAVE, MESH_BROADCAST, 0x8103, 3, 3), 0);
  hear(mf(DAVE, MESH_BROADCAST, 0x8103, 2, 3, 0, 0x5A), 0);
  t0 = now;
  while (!countSent(DAVE, 0x8103) && now - t0 < 20000) run(10);
  CHECK(countSent(DAVE, 0x8103) == 1 && now - t0 >= 16 * 8, "router late: relays too, after the others (%u ms)", now - t0);
  sent.clear();
  meshAnnounce();
  run(1000);
  bool roleSent = false;
  for (auto &p : sent) {
    Decoded d = decode(p, mfKey);
    mt::User u;
    if (d.ok && d.d.port == mt::PORT_NODEINFO && mt::userDecode(d.d.payload, d.d.payloadLen, u)) roleSent |= u.role == 11;
  }
  CHECK(roleSent, "node info announces ROUTER_LATE (11)");
  settings.meshRole = ROLE_CLIENT;

  // More nodes than the handheld's 80 are kept
  for (uint32_t i = 0; i < 350; i++) {
    hear(mf(0x90000000 + i, MESH_BROADCAST, 0x9000 + i, 0, 3, 0, 0x5A));
    run(20);
  }
  CHECK(meshNodeCount() == 300 && meshNodeAt(0).num == 0x90000000 + 349, "300 nodes kept, newest first");
  CHECK(meshNodeExtraAt(0).packets == 1 && meshNodeExtraAt(0).via == 0x5A, "  with packet count and relay");

  // Buckets close on the wall clock
  int buckets = trafficBucketCount();
  clockSet = true;
  run(20);
  CHECK(trafficNow().slot && trafficBucketCount() == buckets, "the running bucket takes the clock's slot");
  trafficSave();
  CHECK(trafficBucketCount() == buckets + 1 && trafficBucketAt(buckets).rx > 350, "saving stores it (%u heard)",
        trafficBucketAt(buckets).rx);
  clockSet = false;
#endif

  // millis() starts over after 49.7 days: airtime must keep rotating out
  settings.meshRole = ROLE_CLIENT;
  now = 0xFFFFFFFF - 60000;
  meshStats();
  for (int i = 0; i < 20; i++) hear(text(BOB, MESH_BROADCAST, 0xA000 + i, "w", 0, 3));
  run(1000);
  float busy = meshStats().chUtil;
  run(3700000);
  CHECK(now < 4000000 && busy > 0.2f && meshStats().chUtil < busy, "airtime rotates out across the millis() wrap (%.2f -> %.2f %%)",
        busy, meshStats().chUtil);

  printf("%s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
  return failures ? 1 : 0;
}
