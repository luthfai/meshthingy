// Runs the real phone-app protocol (src/phone/) against the real mesh router
// and a fake radio: a simulated Meshtastic phone app writes ToRadio protobufs,
// and what comes out on FromRadio (and over the air) is decoded and checked.
// Wire shapes were verified against the stock Meshtastic 2.7.26 protos and
// PhoneAPI.cpp (meshtastic/firmware).
#include <Arduino.h>
#include <LittleFS.h>
#include <deque>
#include <string>
#include <vector>
#include "clock.h"
#include "mesh.h"
#include "meshproto.h"
#include "phone.h"
#include "phone_proto.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "../../src/mesh/lora.h"

// ---- environment (as in routertest.cpp) ----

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
bool clockValid() { return false; }
void clockResume() {}
void clockSetFromMesh(uint32_t) {}
bool clockFromMesh() { return false; }
void gpsPower(bool) {}
int hostReboots = 0;
void restartToLauncher() { hostReboots++; }
void historySave() {}
static Readings readings;
const Readings &sensorsRead() { return readings; }
static BatteryInfo batt = {3.9f, 3.9f, 64, false, ChargeState::Battery};
const BatteryInfo &battery() { return batt; }

// ---- fake radio ----

struct Packet {
  std::vector<uint8_t> bytes;
  float snr;
};
static std::deque<Packet> air;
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

// ---- test plumbing ----

static int failures = 0;
#define CHECK(cond, ...)                 \
  do {                                   \
    bool pass_ = (cond); /* once: some conditions consume */ \
    printf(pass_ ? "ok    " : "FAIL  ");  \
    if (!pass_) failures++;              \
    printf(__VA_ARGS__);                 \
    printf("\n");                        \
  } while (0)

static const uint32_t US = 0xABCD1234, ALICE = 0x11112222, BOB = 0x33334444;
static const uint8_t mac[6] = {0x24, 0x0A, 0xAB, 0xCD, 0x12, 0x34};
static const uint32_t ABSENT = 0x7FFFFFFEu;

// A lenient protobuf reader.
struct Pr {
  const uint8_t *p, *end;
  bool ok = true;
  Pr(const uint8_t *b, size_t n) : p(b), end(b + n) {}
  uint64_t varint() {
    uint64_t v = 0;
    for (int s = 0; s < 64; s += 7) {
      if (p >= end) return ok = false, 0;
      uint8_t b = *p++;
      v |= (uint64_t)(b & 0x7F) << s;
      if (!(b & 0x80)) return v;
    }
    return ok = false, 0;
  }
  uint32_t fixed32() {
    if (end - p < 4) return ok = false, 0;
    uint32_t v = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    p += 4;
    return v;
  }
  bool bytes(const uint8_t *&b, size_t &n) {
    uint64_t l = varint();
    if (!ok || l > (uint64_t)(end - p)) return ok = false;
    b = p;
    n = (size_t)l;
    p += n;
    return true;
  }
  bool next(uint32_t &f, uint8_t &wt) {
    if (!ok || p >= end) return false;
    uint64_t t = varint();
    f = (uint32_t)(t >> 3);
    wt = (uint8_t)(t & 7);
    return ok && f;
  }
  void skip(uint8_t wt) {
    const uint8_t *b;
    size_t n;
    switch (wt) {
      case 0: varint(); break;
      case 1:
        if (end - p >= 8) p += 8;
        else ok = false;
        break;
      case 2: bytes(b, n); break;
      case 5: fixed32(); break;
      default: ok = false;
    }
  }
  struct F {
    uint32_t num;
    uint8_t wt;
    const uint8_t *start;  // value bytes (varint: its digits; LEN: the payload)
    size_t len;
  };
  std::vector<F> fields() {
    std::vector<F> out;
    Pr r(p, end - p);
    uint32_t f;
    uint8_t wt;
    while (r.next(f, wt)) {
      F g = {f, wt, r.p, 0};
      switch (wt) {
        case 0: r.varint(); g.len = r.p - g.start; break;
        case 1:
          if (r.end - r.p >= 8) { g.len = 8; r.p += 8; }
          else r.ok = false;
          break;
        case 2: {
          const uint8_t *b;
          size_t n;
          r.bytes(b, n);
          g.start = b;
          g.len = n;
        } break;
        case 5: r.fixed32(); g.len = 4; break;
        default: r.ok = false;
      }
      out.push_back(g);
    }
    return out;
  }
};

// Top-level field lookups (varint fields).
static uint32_t fieldVarint(const uint8_t *b, size_t n, uint32_t f) {
  for (auto &g : Pr(b, n).fields())
    if (g.num == f) {
      uint64_t v = 0;
      for (size_t i = g.len; i-- > 0;) v = (v << 7) | (g.start[i] & 0x7F);
      return (uint32_t)v;
    }
  return ABSENT;
}
// Top-level fixed32 fields (MeshPacket from / to / id).
static uint32_t fieldFixed32(const uint8_t *b, size_t n, uint32_t f) {
  for (auto &g : Pr(b, n).fields())
    if (g.num == f)
      return g.wt == 5 ? (g.start[0] | (uint32_t)g.start[1] << 8 | (uint32_t)g.start[2] << 16 |
                          (uint32_t)g.start[3] << 24)
                       : 0x7FFFFFFFu;
  return ABSENT;
}

// Mesh packets over the air (built the way stock builds them)
static mt::Key key;
static std::vector<uint8_t> airPacket(uint32_t from, uint32_t to, uint32_t id, uint8_t hopLimit,
                                      bool wantAck, uint32_t port, const void *payload, size_t len,
                                      uint32_t requestId = 0) {
  uint8_t buf[256];
  mt::Header h = {to, from, id, hopLimit, hopLimit, wantAck, false, 8, 0, (uint8_t)from};
  mt::headerWrite(h, buf);
  mt::Data d = {};
  d.port = port;
  d.payload = (const uint8_t *)payload;
  d.payloadLen = len;
  d.requestId = requestId;
  d.hasBitfield = true;
  d.bitfield = 1;
  size_t n = mt::dataEncode(d, buf + 16, 239);
  mt::crypt(key, from, id, buf + 16, n);
  return std::vector<uint8_t>(buf, buf + 16 + n);
}
static void hear(const std::vector<uint8_t> &p, float snr = 5) { air.push_back({p, snr}); }

struct Decoded {
  mt::Header h;
  mt::Data d;
  bool ok;
  uint8_t plain[256];  // owns the decrypted payload (d.payload points here)
};
static Decoded decodeAir(const std::vector<uint8_t> &p) {
  Decoded r = {};
  mt::headerRead(p.data(), r.h);
  size_t n = p.size() - 16;
  memcpy(r.plain, p.data() + 16, n);
  mt::crypt(key, r.h.from, r.h.id, r.plain, n);
  r.ok = mt::dataDecode(r.plain, n, r.d);
  return r;
}

// What the app writes to ToRadio, one complete protobuf per write.
static std::vector<uint8_t> wantConfig(uint32_t nonce) {
  std::vector<uint8_t> v = {0x18};  // field 3, varint
  uint32_t x = nonce;
  for (;;) {
    uint8_t b = x & 0x7F;
    x >>= 7;
    if (x) v.push_back(b | 0x80);
    else {
      v.push_back(b);
      break;
    }
  }
  return v;
}
static const std::vector<uint8_t> toRadioDisconnect = {0x20, 0x01};
static std::vector<uint8_t> toRadioHeartbeat(uint32_t nonce) {
  return std::vector<uint8_t>{0x3A, 0x02, 0x08, (uint8_t)nonce};  // field 7 {nonce}
}
static std::vector<uint8_t> toRadioPacket(uint32_t to, uint32_t id, uint8_t channel, uint32_t port,
                                          const char *payload, bool wantAck) {
  std::vector<uint8_t> d;  // Data {portnum, payload}
  d.insert(d.end(), {0x08, (uint8_t)port});
  d.push_back(0x12);
  d.push_back((uint8_t)strlen(payload));
  for (const char *c = payload; *c; c++) d.push_back((uint8_t)*c);
  std::vector<uint8_t> mp;  // MeshPacket {from, to, channel, decoded, id, want_ack}
  mp.insert(mp.end(), {0x0D, 0, 0, 0, 0});  // from = 0: the app is the local node
  mp.insert(mp.end(), {0x15, (uint8_t)to, (uint8_t)(to >> 8), (uint8_t)(to >> 16), (uint8_t)(to >> 24)});
  if (channel) mp.insert(mp.end(), {0x18, channel});
  mp.insert(mp.end(), {0x22, (uint8_t)d.size()});
  mp.insert(mp.end(), d.begin(), d.end());
  mp.insert(mp.end(), {0x35, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)});
  if (wantAck) mp.insert(mp.end(), {0x50, 0x01});
  std::vector<uint8_t> t = {0x0A, (uint8_t)mp.size()};
  t.insert(t.end(), mp.begin(), mp.end());
  return t;
}
// An admin request: Data {portnum = 6, payload = AdminMessage} to our own node.
static std::vector<uint8_t> toRadioAdmin(uint32_t id, const std::vector<uint8_t> &admin) {
  std::vector<uint8_t> d;
  d.insert(d.end(), {0x08, 0x06});
  d.push_back(0x12);
  d.push_back((uint8_t)admin.size());
  d.insert(d.end(), admin.begin(), admin.end());
  std::vector<uint8_t> mp;
  mp.insert(mp.end(), {0x0D, 0, 0, 0, 0});
  mp.insert(mp.end(), {0x15, (uint8_t)US, (uint8_t)(US >> 8), (uint8_t)(US >> 16), (uint8_t)(US >> 24)});
  mp.insert(mp.end(), {0x22, (uint8_t)d.size()});
  mp.insert(mp.end(), d.begin(), d.end());
  mp.insert(mp.end(), {0x35, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)});
  std::vector<uint8_t> t = {0x0A, (uint8_t)mp.size()};
  t.insert(t.end(), mp.begin(), mp.end());
  return t;
}

// The app's FromRadio side: drain what the board pushed.
static std::vector<std::vector<uint8_t>> drain() {
  std::vector<std::vector<uint8_t>> items;
  for (int i = 0; i < 500; i++) {
    uint8_t buf[512];
    size_t n = phoneFromRadioPop(buf, sizeof buf);
    if (!n) break;
    items.emplace_back(buf, buf + n);
  }
  return items;
}
static void run(uint32_t ms, std::vector<std::vector<uint8_t>> *collect = nullptr) {
  for (uint32_t t = 0; t < ms; t += 10) {
    now += 10;
    meshService();
    phoneService();
    auto items = drain();
    if (collect)
      for (auto &m : items) collect->push_back(m);
  }
}
// Run the handshake to its config_complete (or bail out).
static std::vector<std::vector<uint8_t>> handshakeDrain(int maxTicks = 400) {
  std::vector<std::vector<uint8_t>> all;
  for (int i = 0; i < maxTicks; i++) {
    phoneService();
    auto items = drain();
    for (auto &it : items) all.push_back(it);
    if (!all.empty()) {
      Pr r(all.back().data(), all.back().size());
      uint32_t f;
      uint8_t wt;
      if (r.next(f, wt) && f == ph::FROM_CONFIG_COMPLETE) break;
    }
  }
  return all;
}
static uint32_t fromRadioTag(const std::vector<uint8_t> &m) {
  Pr r(m.data(), m.size());
  uint32_t f;
  uint8_t wt;
  return r.next(f, wt) ? f : 0;
}
// The outer MeshPacket of a FromRadio.packet (sub of field 2)
static std::vector<uint8_t> packetSub(const std::vector<uint8_t> &m) {
  Pr r(m.data(), m.size());
  uint32_t f;
  uint8_t wt;
  const uint8_t *b;
  size_t n;
  if (r.next(f, wt) && f == ph::FROM_PACKET && r.bytes(b, n)) return {b, b + n};
  return {};
}

// One admin request through the phone layer: the AdminMessage fields of any
// response (by request_id) and the local routing error (-1 = none came).
struct AdminResult {
  std::vector<uint32_t> fields;
  std::vector<std::vector<uint8_t>> values;
  int error = -1;
};
static AdminResult adminRoundTrip(uint32_t id, const std::vector<uint8_t> &a) {
  AdminResult res;
  auto t = toRadioAdmin(id, a);
  phoneToRadioData(t.data(), t.size());
  phoneService();
  for (auto &m : drain()) {
    if (fromRadioTag(m) != ph::FROM_PACKET) continue;
    auto sub = packetSub(m);
    for (auto &g : Pr(sub.data(), sub.size()).fields()) {
      if (g.num != 4 || fieldVarint(g.start, g.len, 6) != id) continue;
      uint32_t port = fieldVarint(g.start, g.len, 1);
      for (auto &fg : Pr(g.start, g.len).fields()) {
        if (fg.num != 2) continue;
        for (auto &x : Pr(fg.start, fg.len).fields()) {
          if (port == mt::PORT_ADMIN) {
            res.fields.push_back(x.num);
            res.values.emplace_back(x.start, x.start + x.len);
          } else if (port == mt::PORT_ROUTING && x.num == 3) {
            res.error = x.len ? x.start[0] : 0;
          }
        }
      }
    }
  }
  return res;
}

int main() {
  srand(1);
  const uint8_t one = 1;
  mt::keyFromPsk(&one, 1, key);
  settingsReset();
  settings.ownerVersion = 255;  // no owner defaults: US, LongFast, one channel
  for (int i = 0; i < mt::REGION_COUNT; i++)
    if (!strcmp(mt::REGIONS[i].name, "US")) settings.region = i;
  meshBegin();
  phoneBegin();
  CHECK(meshActive() && meshNodeNum() == US, "radio up as !%08x, phone protocol ready", meshNodeNum());

  // ---- ToRadio codec, byte for byte ----
  {
    ph::ToRadio tr;
    const uint8_t wc[2] = {0x18, 0x07};
    CHECK(ph::toRadioDecode(wc, 2, tr) && tr.kind == 2 && tr.nonce == 7, "want_config: 18 07");
    const uint8_t dc[2] = {0x20, 0x01};
    CHECK(ph::toRadioDecode(dc, 2, tr) && tr.kind == 3, "disconnect: 20 01");
    const uint8_t hb[4] = {0x3A, 0x02, 0x08, 0x01};
    CHECK(ph::toRadioDecode(hb, 4, tr) && tr.kind == 4 && tr.nonce == 1, "heartbeat: 3A 02 08 01");
    CHECK(!ph::toRadioDecode(wc, 0, tr), "empty ToRadio rejected");
  }

  // ---- FromRadio encoders, byte for byte ----
  {
    uint8_t b[64];
    CHECK(ph::wrapScalar(ph::FROM_CONFIG_COMPLETE, 42, b, sizeof b) == 2 && b[0] == 0x38 && b[1] == 0x2A,
          "config_complete(42) = 38 2A");
    uint8_t q[24];
    size_t n = ph::queueStatusMsg({0, 8, 8, 0}, q, sizeof q);
    CHECK(n == 4 && q[0] == 0x10 && q[1] == 0x08 && q[2] == 0x18 && q[3] == 0x08, "queueStatus = 10 08 18 08");
    // Config has no id field: the oneof payload IS the field (device = 1, lora = 6)
    const uint8_t dev[3] = {0x08, 0x01, 0x02};
    uint8_t c[32];
    n = ph::configMsg(ph::CFG_DEVICE, dev, 3, c, sizeof c);
    CHECK(n == 5 && c[0] == 0x0A && c[1] == 3 && !memcmp(c + 2, dev, 3), "config(device) = 0A 03 <sub>");
    n = ph::configMsg(ph::CFG_LORA, dev, 3, c, sizeof c);
    CHECK(n == 5 && c[0] == 0x32 && c[1] == 3, "config(lora) is oneof field 6");
    n = ph::configMsg(ph::CFG_DEVICE_UI, nullptr, 0, c, sizeof c);
    CHECK(n == 2 && c[0] == 0x52 && c[1] == 0, "config(device_ui, empty) = 52 00");
    n = ph::moduleConfigMsg(ph::MOD_TAK, dev, 3, c, sizeof c);
    CHECK(n == 6 && c[0] == 0x82 && c[1] == 0x01, "moduleConfig(tak) is oneof field 16 (varint tag)");
    n = ph::moduleConfigMsg(ph::MOD_TELEMETRY, nullptr, 0, c, sizeof c);
    CHECK(n == 2 && c[0] == 0x32 && c[1] == 0, "moduleConfig(telemetry, empty) = 32 00");
  }

  // ---- the handshake ----
  std::vector<uint8_t> aliceUser;
  {
    mt::User au = {};
    strcpy(au.id, "!11112222");
    strcpy(au.longName, "Alice phone");
    strcpy(au.shortName, "ALC");
    au.hwModel = 43;
    uint8_t ub[96];
    size_t un = mt::userEncode(au, mac, ub, sizeof ub);
    hear(airPacket(ALICE, MESH_BROADCAST, 0x1001, 3, false, mt::PORT_NODEINFO, ub, un));
    run(50);
    CHECK(meshFindNode(ALICE) != nullptr, "Alice in the node table");

    phoneToRadioData(wantConfig(7).data(), wantConfig(7).size());
    auto items = handshakeDrain();
    std::vector<uint32_t> seq;
    for (auto &m : items) seq.push_back(fromRadioTag(m));
    std::vector<uint32_t> want = {3, 17, 4, 13};
    for (int i = 0; i < 8; i++) want.push_back(10);  // 8 channel slots, as stock (1 used + 7 DISABLED)
    for (int i = 0; i < 10; i++) want.push_back(5);
    for (int i = 0; i < 16; i++) want.push_back(9);
    want.push_back(4);  // Alice
    want.push_back(7);  // complete
    CHECK(seq.size() == want.size() && !memcmp(seq.data(), want.data(), want.size() * 4),
          "handshake order (got %u items)", (unsigned)seq.size());
    if (seq.size() == want.size()) {
      // my_info
      {
        auto sub = Pr(items[0].data(), items[0].size());
        uint32_t f;
        uint8_t wt;
        sub.next(f, wt);
        const uint8_t *s;
        size_t n;
        sub.bytes(s, n);
        CHECK(fieldVarint(s, n, 1) == US, "  my_info: our node number");
        CHECK(fieldVarint(s, n, 11) == 30200, "  my_info: min app 3.2.00");
        bool pio = false;
        for (auto &g : Pr(s, n).fields())
          if (g.num == 13 && g.len >= 10 && !memcmp(g.start, "meshthingy", 10)) pio = true;
        CHECK(pio, "  my_info: pio env \"meshthingy\"");
      }
      // own node_info
      {
        Pr r(items[2].data(), items[2].size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        CHECK(fieldVarint(s, n, 1) == US, "  own node_info: our number");
        bool fav = false, uid = false, lname = false, hasHops = false;
        for (auto &g : Pr(s, n).fields()) {
          if (g.num == 10) fav = g.len == 1 && g.start[0] == 1;
          if (g.num == 9) hasHops = true;
          if (g.num == 2)
            for (auto &fg : Pr(g.start, g.len).fields()) {
              if (fg.num == 1 && fg.len == 9 && !memcmp(fg.start, "!abcd1234", 9)) uid = true;
              if (fg.num == 2 && fg.len == 15 && !memcmp(fg.start, "meshthingy 1234", 15)) lname = true;
            }
        }
        CHECK(uid && lname, "  own node_info: user !abcd1234 \"meshthingy 1234\"");
        CHECK(fav, "  own node_info: favourite");
        CHECK(!hasHops, "  own node_info: no hops_away, as stock sends");
      }
      // metadata
      {
        Pr r(items[3].data(), items[3].size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        bool fw = false;
        for (auto &g : Pr(s, n).fields())
          if (g.num == 1 && g.len == 6 && !memcmp(g.start, "2.7.26", 6)) fw = true;
        CHECK(fw, "  metadata: firmware 2.7.26");
        CHECK(fieldVarint(s, n, 2) == 24, "  metadata: device state version 24");
        CHECK(fieldVarint(s, n, 9) == 255, "  metadata: hardware PRIVATE");
        CHECK(fieldVarint(s, n, 12) == 0x7FDF, "  metadata: only telemetry not excluded (0x7FDF)");
      }
      // the channel: LongFast, primary, index 0
      {
        Pr r(items[4].data(), items[4].size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        int32_t idx = (int32_t)fieldVarint(s, n, 1);
        if (idx == (int32_t)ABSENT) idx = 0;  // index 0 is not written
        uint32_t role = fieldVarint(s, n, 3);
        bool name = false, psk = false;
        for (auto &g : Pr(s, n).fields())
          if (g.num == 2)
            for (auto &sg : Pr(g.start, g.len).fields()) {
              if (sg.num == 3 && !memcmp(sg.start, "LongFast", 8)) name = true;
              if (sg.num == 2 && sg.len == 1 && sg.start[0] == 1) psk = true;  // public-default key
            }
        CHECK(idx == 0 && role == 1 && name && psk,
              "  channel 0: LongFast, primary, public-default key (1-byte marker, as stock)");
      }
      // an unused slot: index 7, role DISABLED (0, so absent)
      {
        Pr r(items[11].data(), items[11].size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        CHECK(f == ph::FROM_CHANNEL && fieldVarint(s, n, 1) == 7 && fieldVarint(s, n, 3) == ABSENT,
              "  channel slot 7: DISABLED, as stock sends the unused slots");
      }
      // the ten configs
      for (int i = 0; i < 10; i++) {
        auto m = items[12 + i];  // after 4 + 8 channel slots
        Pr r(m.data(), m.size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        if (!r.bytes(s, n)) continue;
        // the Config oneof: a single field, number = i+1
        Pr c(s, n);
        uint32_t cf;
        uint8_t cwt;
        const uint8_t *cs;
        size_t cn;
        if (!c.next(cf, cwt) || cf != (uint32_t)(i + 1) || cwt != 2 || !c.bytes(cs, cn) ||
            c.p != c.end) {
          printf("FAIL  config %d: not a single oneof field\n", i + 1);
          failures++;
          continue;
        }
        if (cf == ph::CFG_DEVICE)
          CHECK(fieldVarint(cs, cn, 7) == 10800 && fieldVarint(cs, cn, 9) == ABSENT &&
                    fieldVarint(cs, cn, 12) == 1,
                "  config(device): node info 3 h, NOT managed (the app would lock its settings), no LED heartbeat");
        if (cf == ph::CFG_POSITION)
          CHECK(fieldVarint(cs, cn, 1) == 900 && fieldVarint(cs, cn, 4) == 1 &&
                    fieldVarint(cs, cn, 13) == 1,
                "  config(position): 15 min broadcast, GPS on");
        if (cf == ph::CFG_POWER)
          CHECK(fieldVarint(cs, cn, 1) == 1 && fieldVarint(cs, cn, 2) == AUTO_OFF_MIN[settings.autoOff] * 60 &&
                    fieldVarint(cs, cn, 7) == 60,
                "  config(power): auto off %u s, light sleep", AUTO_OFF_MIN[settings.autoOff] * 60);
        if (cf == ph::CFG_NETWORK) {
          bool ntp = false;
          for (auto &g : Pr(cs, cn).fields())
            if (g.num == 5 && !memcmp(g.start, "pool.ntp.org", 12)) ntp = true;
          CHECK(fieldVarint(cs, cn, 1) == 1 && ntp, "  config(network): wifi on, NTP");
        }
        if (cf == ph::CFG_DISPLAY)
          CHECK(fieldVarint(cs, cn, 1) == SCREEN_OFF_S[settings.screenOff] &&
                    fieldVarint(cs, cn, 10) == 1 && fieldVarint(cs, cn, 13) == 1,
                "  config(display): %u s, motion wake, long name", SCREEN_OFF_S[settings.screenOff]);
        if (cf == ph::CFG_LORA) {
          int32_t preset = (int32_t)fieldVarint(cs, cn, 2);
          if (preset == (int32_t)ABSENT) preset = 0;  // LONG_FAST is not written
          CHECK(fieldVarint(cs, cn, 1) == 1 && preset == mt::PRESETS[settings.preset].code &&
                    fieldVarint(cs, cn, 7) == mt::REGIONS[settings.region].code &&
                    fieldVarint(cs, cn, 8) == settings.hopLimit && fieldVarint(cs, cn, 9) == 1 &&
                    fieldVarint(cs, cn, 10) == 22,
                "  config(lora): preset, US, hop %u, 22 dBm", settings.hopLimit);
        }
        if (cf == ph::CFG_BLUETOOTH)
          CHECK(fieldVarint(cs, cn, 2) == 2, "  config(bluetooth): NO_PIN");
      }
      // module config 6 (telemetry)
      {
        auto m = items[22 + 5];
        Pr r(m.data(), m.size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        Pr c(s, n);
        uint32_t cf;
        uint8_t cwt;
        c.next(cf, cwt);
        const uint8_t *cs;
        size_t cn;
        c.bytes(cs, cn);
        CHECK(cf == ph::MOD_TELEMETRY && fieldVarint(cs, cn, 1) == 3600 && fieldVarint(cs, cn, 14) == 1,
              "  moduleConfig(telemetry): hourly, enabled");
      }
      // Alice's node_info
      {
        auto m = items[22 + 16];
        Pr r(m.data(), m.size());
        uint32_t f;
        uint8_t wt;
        r.next(f, wt);
        const uint8_t *s;
        size_t n;
        r.bytes(s, n);
        CHECK(fieldVarint(s, n, 1) == ALICE, "  node_info: Alice");
        bool uid = false;
        for (auto &g : Pr(s, n).fields())
          if (g.num == 2)
            for (auto &fg : Pr(g.start, g.len).fields())
              if (fg.num == 1 && !memcmp(fg.start, "!11112222", 9)) uid = true;
        CHECK(uid, "  node_info: Alice's user");
      }
      Pr r(items.back().data(), items.back().size());
      uint32_t f;
      uint8_t wt;
      r.next(f, wt);
      CHECK(f == ph::FROM_CONFIG_COMPLETE && (uint32_t)r.varint() == 7, "config_complete echoes the nonce");
    }
    CHECK(phoneConnected(), "session open after the handshake");
    (void)aliceUser;
  }

  // ---- special nonces ----
  {
    phoneToRadioData(wantConfig(69421).data(), wantConfig(69421).size());
    auto items = handshakeDrain();
    std::vector<uint32_t> seq;
    for (auto &m : items) seq.push_back(fromRadioTag(m));
    CHECK(seq.size() == 3 && seq[0] == 4 && seq[1] == 4 && seq[2] == 7,
          "nodes-only nonce: our node + Alice + complete");
    phoneToRadioData(wantConfig(69420).data(), wantConfig(69420).size());
    items = handshakeDrain();
    seq.clear();
    int nodes = 0;
    for (size_t i = 0; i < items.size(); i++) {
      uint32_t t = fromRadioTag(items[i]);
      seq.push_back(t);
      if (t == 4 && i + 1 < items.size()) nodes++;
    }
    CHECK(seq.size() == 39 && nodes == 1, "config-only nonce: %u items, no other node infos",
          (unsigned)seq.size());
  }

  // ---- a DM from the app: the app's packet id goes over the air ----
  {
    sent.clear();
    auto t = toRadioPacket(BOB, 0x9001, 0, mt::PORT_TEXT, "hi bob", true);
    phoneToRadioData(t.data(), t.size());
    phoneService();
    drain();
    run(2000);
    std::vector<std::vector<uint8_t>> items;
    bool found = false;
    for (auto &p : sent) {
      Decoded d = decodeAir(p);
      if (d.h.from != US) continue;
      if (d.h.to == BOB && d.h.id == 0x9001 && d.ok && d.d.port == mt::PORT_TEXT &&
          !memcmp(d.d.payload, "hi bob", 6))
        found = d.h.wantAck;
    }
    CHECK(found, "app DM over the air with the app's id 0x9001, want_ack");
    CHECK(meshMessageCount() >= 1 && meshMessageAt(0).id == 0x9001, "  recorded in the message list");
    // Bob answers
    uint8_t ack[4];
    size_t an = mt::routingAckEncode(ack, sizeof ack);
    hear(airPacket(BOB, US, 0x9101, 3, false, mt::PORT_ROUTING, ack, an, 0x9001), 6);
    run(5000, &items);
    bool routingOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      // the peer's packet, unchanged: from = Bob, outer id = Bob's 0x9101
      if (fieldFixed32(sub.data(), sub.size(), 1) != BOB) continue;
      if (fieldFixed32(sub.data(), sub.size(), 6) != 0x9101) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 1) != mt::PORT_ROUTING) continue;
        if (fieldVarint(g.start, g.len, 6) != 0x9001) continue;  // Data.request_id
        for (auto &fg : Pr(g.start, g.len).fields())
          if (fg.num == 2)
            for (auto &rg : Pr(fg.start, fg.len).fields())
              if (rg.num == 3 && rg.len == 1 && rg.start[0] == 0) routingOk = true;
      }
    }
    CHECK(routingOk, "Bob's ACK: FromRadio routing NONE (his packet, request_id 0x9001)");
    CHECK(meshMessageAt(0).status == MsgStatus::Delivered, "  status Delivered");
  }

  // ---- a DM nobody answers: retries exhaust, the app gets a synthesized NAK ----
  {
    sent.clear();
    drain();
    auto t = toRadioPacket(BOB, 0x9002, 0, mt::PORT_TEXT, "hello?", true);
    phoneToRadioData(t.data(), t.size());
    phoneService();
    drain();
    std::vector<std::vector<uint8_t>> items;
    run(45000, &items);
    bool nakOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0x9002) continue;  // Data.request_id
        if (fieldVarint(g.start, g.len, 1) != mt::PORT_ROUTING) continue;
        if (fieldFixed32(sub.data(), sub.size(), 1) != US) continue;  // synthesized, from us
        if (fieldFixed32(sub.data(), sub.size(), 6) == 0x9002) continue;  // fresh outer id
        for (auto &fg : Pr(g.start, g.len).fields())
          if (fg.num == 2)
            for (auto &rg : Pr(fg.start, fg.len).fields())
              if (rg.num == 3 && rg.len == 1 && rg.start[0] == 5) nakOk = true;  // MAX_RETRANSMIT
      }
    }
    int tries = 0;
    for (auto &p : sent) {
      Decoded d = decodeAir(p);
      if (d.h.from == US && d.h.to == BOB && d.h.id == 0x9002 && d.ok) tries++;
    }
    CHECK(nakOk, "unanswered DM: FromRadio routing MAX_RETRANSMIT, as stock (request_id 0x9002, fresh id)");
    CHECK(tries == 3, "  sent 3 times before giving up");
    CHECK(meshMessageAt(0).status == MsgStatus::Failed, "  message marked failed");
  }

  // ---- channel messages from the app (want_ack set, as the app does) ----
  // The synthesized routing error for request id `id` in the collected items, -1 = none.
  auto routingFor = [](const std::vector<std::vector<uint8_t>> &items, uint32_t id) {
    int err = -1;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4 || fieldVarint(g.start, g.len, 6) != id) continue;
        if (fieldVarint(g.start, g.len, 1) != mt::PORT_ROUTING) continue;
        for (auto &fg : Pr(g.start, g.len).fields())
          if (fg.num == 2)
            for (auto &rg : Pr(fg.start, fg.len).fields())
              if (rg.num == 3) err = rg.len ? rg.start[0] : 0;
      }
    }
    return err;
  };
  {
    // nobody repeats it: retried, then MAX_RETRANSMIT (the app shows it failed)
    sent.clear();
    drain();
    auto t = toRadioPacket(MESH_BROADCAST, 0x9101, 0, mt::PORT_TEXT, "anyone?", true);
    phoneToRadioData(t.data(), t.size());
    phoneService();
    std::vector<std::vector<uint8_t>> items;
    run(45000, &items);
    int tries = 0;
    bool ackBit = false;
    for (auto &p : sent) {
      Decoded d = decodeAir(p);
      if (d.h.from == US && d.h.to == MESH_BROADCAST && d.h.id == 0x9101 && d.ok) {
        tries++;
        ackBit = d.h.wantAck;
      }
    }
    CHECK(tries == 3 && ackBit, "app channel message, no rebroadcast: sent 3 times with want_ack");
    CHECK(routingFor(items, 0x9101) == 5, "  then MAX_RETRANSMIT to the app, as stock");
  }
  {
    // someone repeats it: implicit ACK -> NONE to the app, no more retries
    sent.clear();
    drain();
    auto t = toRadioPacket(MESH_BROADCAST, 0x9102, 0, mt::PORT_TEXT, "hello mesh", true);
    phoneToRadioData(t.data(), t.size());
    phoneService();
    std::vector<std::vector<uint8_t>> items;
    run(3000, &items);
    CHECK(!sent.empty(), "app channel message: on the air");
    if (!sent.empty()) {
      std::vector<uint8_t> echo = sent.back();
      echo[12] = (echo[12] & ~7) | 2;  // a neighbour's copy: hop limit 3 -> 2
      echo[15] = 0x42;                 // relayed by someone else
      hear(echo, 3);
    }
    run(45000, &items);
    int tries = 0;
    for (auto &p : sent) {
      Decoded d = decodeAir(p);
      if (d.h.from == US && d.h.id == 0x9102 && d.ok) tries++;
    }
    CHECK(routingFor(items, 0x9102) == 0, "  rebroadcast heard: routing NONE to the app (implicit ACK)");
    CHECK(tries == 1, "  and no retries after it");
  }
  {
    // every app send gets a QueueStatus naming it, as stock
    drain();
    auto t = toRadioPacket(MESH_BROADCAST, 0x9103, 0, mt::PORT_TEXT, "queued?", true);
    phoneToRadioData(t.data(), t.size());
    phoneService();
    auto items = drain();
    bool q = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_QUEUE_STATUS) continue;
      Pr r(m.data(), m.size());
      uint32_t f;
      uint8_t wt;
      const uint8_t *b;
      size_t n;
      if (r.next(f, wt) && r.bytes(b, n) && fieldVarint(b, n, 4) == 0x9103 && fieldVarint(b, n, 1) == ABSENT)
        q = true;  // mesh_packet_id = the app's id, res 0 (not written)
    }
    CHECK(q, "app send: QueueStatus res 0 with mesh_packet_id");
    run(45000);  // let it finish
  }
  {
    // a message typed on the board itself: the app gets a copy (stock ccToPhone)
    sent.clear();
    drain();
    CHECK(meshSendText("typed on the board", MESH_BROADCAST, 0), "board sends a channel message");
    std::vector<std::vector<uint8_t>> items = drain();
    uint32_t id = meshMessageAt(0).id;
    bool copy = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (fieldFixed32(sub.data(), sub.size(), 1) != US || fieldFixed32(sub.data(), sub.size(), 6) != id) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields())
        if (g.num == 4 && fieldVarint(g.start, g.len, 1) == mt::PORT_TEXT)
          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2 && fg.len == 18 && !memcmp(fg.start, "typed on the board", 18)) copy = true;
    }
    CHECK(copy, "  the app gets it as a packet from us (same id, text)");
    run(3000, &items);
    if (!sent.empty()) {
      std::vector<uint8_t> echo = sent.back();
      echo[12] = (echo[12] & ~7) | 2;
      echo[15] = 0x42;
      hear(echo, 3);
    }
    run(10000, &items);
    CHECK(routingFor(items, id) == 0, "  rebroadcast heard: routing NONE to the app for it too");
  }

  // ---- heartbeats ----
  {
    drain();
    auto hb = toRadioHeartbeat(0);
    phoneToRadioData(hb.data(), hb.size());
    phoneService();
    auto items = drain();
    bool q = false;
    for (auto &m : items)
      if (fromRadioTag(m) == ph::FROM_QUEUE_STATUS) q = true;
    CHECK(q, "heartbeat: queue status");
    sent.clear();
    hb = toRadioHeartbeat(1);
    phoneToRadioData(hb.data(), hb.size());
    drain();
    run(1000);
    int info = 0;
    for (auto &p : sent) {
      Decoded d = decodeAir(p);
      if (d.h.from == US && d.h.to == MESH_BROADCAST && d.ok && d.d.port == mt::PORT_NODEINFO) info++;
    }
    CHECK(info == 1, "heartbeat nonce 1: nodeinfo ping broadcast");
  }

  // ---- admin ----
  {
    // get_channel 1 (the app numbers channels from 1)
    auto t = toRadioAdmin(0xA001, {0x08, 0x01});
    phoneToRadioData(t.data(), t.size());
    phoneService();
    auto items = drain();
    bool chOk = false, ackOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0xA001) continue;  // Data.request_id
        if (fieldVarint(g.start, g.len, 1) == mt::PORT_ADMIN) {
          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &ag : Pr(fg.start, fg.len).fields())
                if (ag.num == 2) {  // get_channel_response: Channel
                  uint32_t idx = fieldVarint(ag.start, ag.len, 1);
                  if (idx == ABSENT) idx = 0;  // index 0 is not written
                  uint32_t role = fieldVarint(ag.start, ag.len, 3);
                  bool name = false;
                  for (auto &cg : Pr(ag.start, ag.len).fields())
                    if (cg.num == 2)
                      for (auto &sg : Pr(cg.start, cg.len).fields())
                        if (sg.num == 3 && !memcmp(sg.start, "LongFast", 8)) name = true;
                  chOk = idx == 0 && role == 1 && name;
                }
        }
        if (fieldVarint(g.start, g.len, 1) == mt::PORT_ROUTING) {
          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &rg : Pr(fg.start, fg.len).fields())
                if (rg.num == 3 && rg.len == 1 && rg.start[0] == 0) ackOk = true;
        }
      }
    }
    CHECK(chOk, "admin get_channel: LongFast, primary");
    CHECK(ackOk, "  local routing ACK for the admin request");

    // get_owner
    t = toRadioAdmin(0xA002, {0x18, 0x01});
    phoneToRadioData(t.data(), t.size());
    phoneService();
    items = drain();
    bool ownOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0xA002) continue;  // Data.request_id

          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &ag : Pr(fg.start, fg.len).fields())
                if (ag.num == 4) {  // get_owner_response: User
                  bool uid = false, lname = false;
                  for (auto &ug : Pr(ag.start, ag.len).fields()) {
                    if (ug.num == 1 && !memcmp(ug.start, "!abcd1234", 9)) uid = true;
                    if (ug.num == 2 && !memcmp(ug.start, "meshthingy 1234", 15)) lname = true;
                  }
                  ownOk = uid && lname;
                }
        }
    }
    CHECK(ownOk, "admin get_owner: !abcd1234 \"meshthingy 1234\"");

    // get_config DEVICE (the app sends the 0-based enum)
    t = toRadioAdmin(0xA003, {0x28, 0x00});
    phoneToRadioData(t.data(), t.size());
    phoneService();
    items = drain();
    bool devOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0xA003) continue;  // Data.request_id

          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &ag : Pr(fg.start, fg.len).fields())
                if (ag.num == 6) {  // get_config_response: Config
                  Pr c(ag.start, ag.len);
                  uint32_t cf;
                  uint8_t cwt;
                  if (!c.next(cf, cwt) || cf != ph::CFG_DEVICE) continue;
                  const uint8_t *cs;
                  size_t cn;
                  c.bytes(cs, cn);
                  devOk = fieldVarint(cs, cn, 7) == 10800;
                }
        }
    }
    CHECK(devOk, "admin get_config(DEVICE=0): the device config");

    // get_module_config TELEMETRY (0-based: 5)
    t = toRadioAdmin(0xA004, {0x38, 0x05});
    phoneToRadioData(t.data(), t.size());
    phoneService();
    items = drain();
    bool teleOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0xA004) continue;  // Data.request_id

          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &ag : Pr(fg.start, fg.len).fields())
                if (ag.num == 8) {  // get_module_config_response: ModuleConfig
                  Pr c(ag.start, ag.len);
                  uint32_t cf;
                  uint8_t cwt;
                  if (!c.next(cf, cwt) || cf != ph::MOD_TELEMETRY) continue;
                  const uint8_t *cs;
                  size_t cn;
                  c.bytes(cs, cn);
                  teleOk = fieldVarint(cs, cn, 1) == 3600;
                }
        }
    }
    CHECK(teleOk, "admin get_module_config(TELEMETRY=5): hourly");

    // get_device_metadata
    t = toRadioAdmin(0xA005, {0x60, 0x01});
    phoneToRadioData(t.data(), t.size());
    phoneService();
    items = drain();
    bool metaOk = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields()) {
        if (g.num != 4) continue;  // decoded Data
        if (fieldVarint(g.start, g.len, 6) != 0xA005) continue;  // Data.request_id

          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2)
              for (auto &ag : Pr(fg.start, fg.len).fields())
                if (ag.num == 13) {
                  bool fw = false;
                  for (auto &mg : Pr(ag.start, ag.len).fields())
                    if (mg.num == 1 && !memcmp(mg.start, "2.7.26", 6)) fw = true;
                  metaOk = fw;
                }
        }
    }
    CHECK(metaOk, "admin get_device_metadata: firmware 2.7.26");

    // set_owner (User {long_name, short_name} in AdminMessage field 32)
    {
      std::vector<uint8_t> user;
      user.insert(user.end(), {0x12, 10, 'P', 'o', 'c', 'k', 'e', 't', 'M', 'e', 's', 'h'});
      user.insert(user.end(), {0x1A, 3, 'P', 'M', 'S'});
      std::vector<uint8_t> a = {0x82, 0x02, (uint8_t)user.size()};
      a.insert(a.end(), user.begin(), user.end());
      t = toRadioAdmin(0xA006, a);
      phoneToRadioData(t.data(), t.size());
      phoneService();
      drain();
      run(2000);
      CHECK(!strcmp(meshLongName(), "PocketMesh") && !strcmp(meshShortName(), "PMS"),
            "admin set_owner: renamed");
      int info = 0;
      for (auto &p : sent) {
        Decoded d = decodeAir(p);
        if (d.h.from == US && d.h.to == MESH_BROADCAST && d.ok && d.d.port == mt::PORT_NODEINFO) {
          mt::User u;
          if (mt::userDecode(d.d.payload, d.d.payloadLen, u) && !strcmp(u.longName, "PocketMesh")) info++;
        }
      }
      CHECK(info >= 1, "  announced to the mesh");
    }

    // set_channel (Channel {index = 1, settings {psk, name}} in field 33)
    {
      std::vector<uint8_t> psk(16);
      for (int i = 0; i < 16; i++) psk[i] = (uint8_t)(i + 1);
      std::vector<uint8_t> cs;
      cs.insert(cs.end(), {0x12, 16});
      cs.insert(cs.end(), psk.begin(), psk.end());
      cs.insert(cs.end(), {0x1A, 4, 'T', 'E', 'S', 'T'});
      std::vector<uint8_t> ch;
      ch.insert(ch.end(), {0x08, 0x01, 0x12, (uint8_t)cs.size()});
      ch.insert(ch.end(), cs.begin(), cs.end());
      std::vector<uint8_t> a = {0x8A, 0x02, (uint8_t)ch.size()};
      a.insert(a.end(), ch.begin(), ch.end());
      t = toRadioAdmin(0xA007, a);
      phoneToRadioData(t.data(), t.size());
      phoneService();
      drain();
      run(500);
      CHECK(meshChannelCount() == 2 && !strcmp(meshChannelName(1), "TEST"),
            "admin set_channel: channel 1 \"TEST\" added");
      const mt::ChannelSettings *c1 = meshChannelSettingsAt(1);
      CHECK(c1 && c1->pskLen == 16 && c1->psk[0] == 1 && c1->psk[15] == 16, "  the 16-byte key stored");
    }

    // The requests the app sends on its own (stock ACKs or answers all of them)
    AdminResult r = adminRoundTrip(0xA010, {0x08, 0x08});  // get_channel 8 = slot 7, unused
    bool disabled = r.fields.size() == 1 && r.fields[0] == 2 &&
                    fieldVarint(r.values[0].data(), r.values[0].size(), 1) == 7 &&
                    fieldVarint(r.values[0].data(), r.values[0].size(), 3) == ABSENT;
    CHECK(disabled && r.error == 0, "admin get_channel(8): slot 7 answered DISABLED + ACK");
    r = adminRoundTrip(0xA011, {0xDD, 0x02, 0x00, 0x00, 0x60, 0x69});  // set_time_only (fixed32)
    CHECK(r.fields.empty() && r.error == 0, "admin set_time_only: ACK");
    r = adminRoundTrip(0xA012, {0x70, 0x01});  // get_ringtone
    CHECK(r.fields.size() == 1 && r.fields[0] == 15 && r.values[0].empty() && r.error == 0,
          "admin get_ringtone: empty ringtone + ACK");
    r = adminRoundTrip(0xA013, {0x50, 0x01});  // get_canned_message_module_messages
    CHECK(r.fields.size() == 1 && r.fields[0] == 11 && r.error == 0, "admin get_canned_messages: empty + ACK");
    r = adminRoundTrip(0xA014, {0x80, 0x01, 0x01});  // get_device_connection_status (16)
    CHECK(r.fields.size() == 1 && r.fields[0] == 17 && r.error == 0, "admin get_device_connection_status: answered");
    r = adminRoundTrip(0xA015, {0x80, 0x04, 0x01});  // begin_edit_settings (64)
    CHECK(r.fields.empty() && r.error == 0, "admin begin_edit_settings: ACK");
    r = adminRoundTrip(0xA016, {0x88, 0x04, 0x01});  // commit_edit_settings (65)
    CHECK(r.fields.empty() && r.error == 0, "admin commit_edit_settings: ACK");
    r = adminRoundTrip(0xA017, {0xF0, 0x06, 0x01});  // nodedb_reset (100): not done here
    CHECK(r.error == 32, "admin nodedb_reset: BAD_REQUEST (not supported)");
    // with a session_passkey (101) after the request, as the app sends
    r = adminRoundTrip(0xA018, {0x70, 0x01, 0xAA, 0x06, 0x02, 0x11, 0x22});
    CHECK(r.fields.size() == 1 && r.fields[0] == 15 && r.error == 0, "  the session_passkey is ignored");

    // set_config(lora): region / preset / hop limit / slot from the app's radio screen
    {
      Settings saved = settings;
      int tw = -1;
      for (int i = 1; i < mt::REGION_COUNT; i++)
        if (!strcmp(mt::REGIONS[i].name, "TW")) tw = i;
      int mf = -1;
      for (int i = 0; i < mt::PRESET_COUNT; i++)
        if (!strcmp(mt::PRESETS[i].name, "MediumFast")) mf = i;
      std::vector<uint8_t> lora = {0x08, 0x01, 0x10, (uint8_t)mt::PRESETS[mf].code, 0x38,
                                   (uint8_t)mt::REGIONS[tw].code, 0x40, 0x04, 0x58, 0x01};
      std::vector<uint8_t> cfg = {0x32, (uint8_t)lora.size()};
      cfg.insert(cfg.end(), lora.begin(), lora.end());
      std::vector<uint8_t> a = {0x92, 0x02, (uint8_t)cfg.size()};
      a.insert(a.end(), cfg.begin(), cfg.end());
      r = adminRoundTrip(0xA020, a);
      CHECK(r.error == 0 && settings.region == tw && settings.preset == mf && settings.hopLimit == 4 &&
                settings.freqSlot == 1,
            "admin set_config(lora): TW MediumFast, slot 1, hop limit 4 applied");
      // set_config(position): the fixed-position switch and the GPS mode
      std::vector<uint8_t> pa = {0x92, 0x02, 0x06, 0x12, 0x04, 0x18, 0x01, 0x68, 0x02};
      r = adminRoundTrip(0xA021, pa);
      CHECK(r.error == 0 && settings.fixedPos && settings.gpsMode == GPS_OFF,
            "admin set_config(position): fixed position on, GPS NOT_PRESENT -> Off");
      // another section (power) is refused, not silently dropped
      std::vector<uint8_t> pw = {0x92, 0x02, 0x04, 0x1A, 0x02, 0x08, 0x01};
      r = adminRoundTrip(0xA024, pw);
      CHECK(r.error == 32, "admin set_config(power): BAD_REQUEST, nothing silently ignored");
      // set_fixed_position: the phone's location becomes ours
      int32_t la = 250330000, lo = 1215654000;
      std::vector<uint8_t> fx = {0xCA, 0x02, 12, 0x0D};
      for (int i = 0; i < 4; i++) fx.push_back((uint8_t)((uint32_t)la >> (8 * i)));
      fx.push_back(0x15);
      for (int i = 0; i < 4; i++) fx.push_back((uint8_t)((uint32_t)lo >> (8 * i)));
      fx.push_back(0x18);
      fx.push_back(40);
      r = adminRoundTrip(0xA025, fx);
      CHECK(r.error == 0 && settings.fixedPos && settings.fixedLat == la && settings.fixedLon == lo &&
                settings.fixedAlt == 40,
            "admin set_fixed_position: 25.0330, 121.5654, 40 m stored");
      r = adminRoundTrip(0xA026, {0xD0, 0x02, 0x01});
      CHECK(r.error == 0 && !settings.fixedPos && !settings.fixedLat, "admin remove_fixed_position: back to the GPS");
      // set_config(device) with the iOS app's tzdef: the time zone is taken
      std::vector<uint8_t> dev = {0x5A, 0x05, 'C', 'S', 'T', '-', '8'};  // tzdef (11)
      std::vector<uint8_t> dcfg = {0x0A, (uint8_t)dev.size()};
      dcfg.insert(dcfg.end(), dev.begin(), dev.end());
      std::vector<uint8_t> da = {0x92, 0x02, (uint8_t)dcfg.size()};
      da.insert(da.end(), dcfg.begin(), dcfg.end());
      settings.tzMinutes = 0;
      r = adminRoundTrip(0xA022, da);
      CHECK(r.error == 0 && settings.tzMinutes == 480, "admin set_config(device) tzdef CST-8: UTC+8, ACK");
      // and get_config(DEVICE) reports it back, never as "managed"
      r = adminRoundTrip(0xA023, {0x28, 0x00});
      bool tzBack = false, managed = false;
      for (size_t i = 0; i < r.fields.size(); i++)
        if (r.fields[i] == 6)
          for (auto &cg : Pr(r.values[i].data(), r.values[i].size()).fields())
            if (cg.num == 1)
              for (auto &dg : Pr(cg.start, cg.len).fields()) {
                if (dg.num == 11 && dg.len == 5 && !memcmp(dg.start, "UTC-8", 5)) tzBack = true;
                if (dg.num == 9) managed = true;
              }
      CHECK(tzBack && !managed, "admin get_config(DEVICE): tzdef UTC-8, not managed");
      settings = saved;  // back to US LongFast for the rest
      meshApplySettings();
      drain();
    }
  }

  // ---- received mesh text during the session ----
  {
    drain();
    hear(airPacket(ALICE, US, 0xB001, 3, true, mt::PORT_TEXT, "hello phone", 11));
    std::vector<std::vector<uint8_t>> items;
    run(3000, &items);
    bool got = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_PACKET) continue;
      auto sub = packetSub(m);
      if (sub.empty()) continue;
      if (fieldFixed32(sub.data(), sub.size(), 1) != ALICE ||
          fieldFixed32(sub.data(), sub.size(), 2) != US)
        continue;
      for (auto &g : Pr(sub.data(), sub.size()).fields())
        if (g.num == 4 && fieldVarint(g.start, g.len, 1) == mt::PORT_TEXT)
          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 2 && fg.len == 11 && !memcmp(fg.start, "hello phone", 11)) got = true;
    }
    CHECK(got, "Alice's DM arrives in FromRadio as a packet");
  }

  // ---- the live node scan picks up a new node ----
  {
    drain();
    mt::User bu = {};
    strcpy(bu.id, "!33334444");
    strcpy(bu.longName, "Bob base");
    strcpy(bu.shortName, "BOB");
    bu.hwModel = 44;
    uint8_t ub[96];
    size_t un = mt::userEncode(bu, mac, ub, sizeof ub);
    hear(airPacket(BOB, MESH_BROADCAST, 0xC001, 3, false, mt::PORT_NODEINFO, ub, un), 4);
    std::vector<std::vector<uint8_t>> items;
    run(1500, &items);  // past the 500 ms scan
    bool saw = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_NODE_INFO) continue;
      Pr r(m.data(), m.size());
      uint32_t f;
      uint8_t wt;
      r.next(f, wt);
      const uint8_t *s;
      size_t n;
      if (!r.bytes(s, n)) continue;
      if (fieldVarint(s, n, 1) != BOB) continue;
      for (auto &g : Pr(s, n).fields())
        if (g.num == 2)
          for (auto &fg : Pr(g.start, g.len).fields())
            if (fg.num == 3 && !memcmp(fg.start, "BOB", 3)) saw = true;
    }
    CHECK(saw, "Bob's node_info pushed by the 500 ms scan");
  }

  // ---- a node heard without its node info: default names, no position ----
  // (an empty user made the app show a blank name; an empty position would
  // put it at 0, 0)
  {
    drain();
    const uint32_t CAROL = 0x55556666;
    const char *hi = "hi";
    hear(airPacket(CAROL, MESH_BROADCAST, 0xCA01, 3, false, mt::PORT_TEXT, (const uint8_t *)hi, 2), 4);
    std::vector<std::vector<uint8_t>> items;
    run(1500, &items);
    bool saw = false, user = false, pos = false, names = false;
    for (auto &m : items) {
      if (fromRadioTag(m) != ph::FROM_NODE_INFO) continue;
      Pr r(m.data(), m.size());
      uint32_t f;
      uint8_t wt;
      r.next(f, wt);
      const uint8_t *s;
      size_t n;
      if (!r.bytes(s, n)) continue;
      if (fieldVarint(s, n, 1) != CAROL) continue;
      saw = true;
      for (auto &g : Pr(s, n).fields()) {
        if (g.num == 2) {
          user = true;
          bool l = false, sh = false;
          for (auto &ug : Pr(g.start, g.len).fields()) {
            if (ug.num == 2 && ug.len == 15 && !memcmp(ug.start, "Meshtastic 6666", 15)) l = true;
            if (ug.num == 3 && ug.len == 4 && !memcmp(ug.start, "6666", 4)) sh = true;
          }
          names = l && sh;
        }
        if (g.num == 3) pos = true;
      }
    }
    CHECK(saw, "an unnamed node's node_info is pushed");
    CHECK(user && names, "  with stock's default names \"Meshtastic 6666\" / \"6666\" (not blank)");
    CHECK(!pos, "  without a position field");
  }

  // ---- disconnect ----
  {
    phoneToRadioData(toRadioDisconnect.data(), toRadioDisconnect.size());
    phoneService();
    CHECK(!phoneConnected(), "disconnect closes the session");
    hear(airPacket(ALICE, US, 0xD001, 3, false, mt::PORT_TEXT, "after close", 11));
    run(1000);
    CHECK(drain().empty(), "  no more FromRadio packets after the close");
  }

  printf("%s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
  return failures ? 1 : 0;
}
