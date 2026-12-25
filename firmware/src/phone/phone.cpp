// Meshtastic phone-app protocol: the handshake, the ToRadio/FromRadio data
// path, and the mesh hooks (see include/phone.h).
//
// Threading: phoneService() runs on the main loop (from bleService()); the
// NimBLE task only calls phoneToRadioData / phoneFromRadioPop /
// phoneFromRadioTotal, which touch the queues under a spinlock.
#include <Arduino.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "clock.h"
#include "hw.h"
#include "mesh.h"
#include "meshproto.h"
#include "phone.h"
#include "phone_proto.h"
#include "power.h"
#include "sensors.h"
#include "settings.h"
#include "history.h"

namespace {

constexpr int OUT_SLOTS = 16, IN_SLOTS = 8, MSG_CAP = 512;  // 512 = the stock
// MAX_TO_FROM_RADIO_SIZE; a full FromRadio never exceeds it
constexpr int NODE_CAP = MESH_NODE_CAP;
constexpr int PENDING_MAX = 8;
// FromRadio slots the bulk traffic (handshake, node updates) leaves free, so
// messages and delivery updates are never dropped behind a node scan.
constexpr int OUT_RESERVE = 4;
constexpr uint32_t NODE_SCAN_MS = 500;
constexpr uint32_t NONCE_CONFIG_ONLY = 69420, NONCE_NODES_ONLY = 69421;

portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
uint8_t outBuf[OUT_SLOTS][MSG_CAP];
size_t outLen[OUT_SLOTS];
int outHead = 0, outCount = 0;
uint8_t inBuf[IN_SLOTS][MSG_CAP];
size_t inLen[IN_SLOTS];
int inHead = 0, inCount = 0;
uint32_t fromRadioTotal = 0;

// The handshake follows the stock order (PhoneAPI.cpp: "the client apps
// ASSUME THIS SEQUENCE, DO NOT CHANGE IT"):
// my_info, deviceui, own node_info, metadata, channels, config, module
// config, the other node infos, config_complete.
enum class HS { MyInfo, UIData, OwnNode, Metadata, Channels, Config, ModuleConfig, Nodes, Done };
struct Cursor {
  HS step = HS::Done;
  int i = 0;
};
Cursor cur;
bool nodesOnly = false, configOnly = false;
bool session = false;
uint32_t nonce = 0;

// NodeInfos already sent to the app (num + a fingerprint of what we sent),
// so the live scan only updates what changed.
struct SentNode {
  uint32_t num, fp;
};
SentNode sent[NODE_CAP];
int sentCount = 0;

// Phone sends awaiting a delivery update.
struct Pending {
  uint32_t id;
};
Pending pending[PENDING_MAX];

// Local (never over the radio) packet ids for packets we generate for the app
// (admin responses, synthesized NAKs): the app dedupes on them, as stock does
// with fresh router ids. The app correlates them with its own packets on
// Data.request_id, so the outer id may be new.
static uint32_t localId = 1u << 30;

uint32_t lastScanMs = 0;

uint32_t unixNow() { return clockValid() ? (uint32_t)time(nullptr) : 0; }

// ---- queues (push / drain on the main loop, pop / append from the NimBLE task) ----

size_t popOut(uint8_t *buf, size_t cap) {
  portENTER_CRITICAL(&lock);
  size_t n = 0;
  if (outCount) {
    // head stays: it is the next write slot; the read walks backwards from it
    int i = (outHead - outCount + 2 * OUT_SLOTS) % OUT_SLOTS;
    n = outLen[i] < cap ? outLen[i] : cap;
    memcpy(buf, outBuf[i], n);
    outCount--;
  }
  portEXIT_CRITICAL(&lock);
  return n;
}

bool pushOut(const uint8_t *buf, size_t n, int keepFree = 0) {
  if (n > MSG_CAP) return false;
  portENTER_CRITICAL(&lock);
  bool ok = false;
  if (outCount < OUT_SLOTS - keepFree) {
    memcpy(outBuf[outHead], buf, n);
    outLen[outHead] = n;
    outHead = (outHead + 1) % OUT_SLOTS;
    outCount++;
    fromRadioTotal++;
    ok = true;
  }
  portEXIT_CRITICAL(&lock);
  return ok;
}

void appendIn(const uint8_t *buf, size_t n) {
  if (n > MSG_CAP) n = MSG_CAP;
  portENTER_CRITICAL(&lock);
  if (inCount < IN_SLOTS) {
    memcpy(inBuf[inHead], buf, n);
    inLen[inHead] = n;
    inHead = (inHead + 1) % IN_SLOTS;
    inCount++;
  }
  portEXIT_CRITICAL(&lock);
}

void clearOut() {
  portENTER_CRITICAL(&lock);
  outHead = outCount = 0;
  portEXIT_CRITICAL(&lock);
}

// ---- what the app gets: encoders ----

ph::MetadataMsg metadata() {
  ph::MetadataMsg m;
  m.firmwareVersion = "2.7.26";  // what the app already knows this node as
  m.positionFlags = settings.sharePos == SHARE_EXACT ? 0x81  // ALTITUDE | TIMESTAMP
                  : settings.sharePos == SHARE_APPROX ? 0x80  // TIMESTAMP
                                                      : 0;
  // Everything but telemetry, the one module we implement:
  m.excludedModules = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x0010 | 0x0040 | 0x0080 |
                      0x0100 | 0x0200 | 0x0400 | 0x0800 | 0x1000 | 0x2000 | 0x4000;
  return m;
}

size_t encodeMyInfo(uint8_t *buf, size_t cap) {
  ph::MyInfo m;
  m.nodeNum = meshNodeNum();
  m.rebootCount = 0;
  m.minAppVersion = 30200;  // Mmmss: app 2.2.00 or newer
  m.nodedbCount = meshNodeCount() + 1;
  m.pioEnv = "meshthingy";
  uint8_t sub[64];
  size_t n = ph::myInfoMsg(m, sub, sizeof sub);
  return n ? ph::wrap(ph::FROM_MY_INFO, sub, n, buf, cap) : 0;
}

size_t encodeUiData(uint8_t *buf, size_t cap) { return ph::wrap(ph::FROM_DEVICE_UI, nullptr, 0, buf, cap); }

size_t encodeMetadata(uint8_t *buf, size_t cap) {
  uint8_t sub[96];
  size_t n = ph::metadataMsg(metadata(), sub, sizeof sub);
  return n ? ph::wrap(ph::FROM_METADATA, sub, n, buf, cap) : 0;
}

// Stock always has 8 channel slots; the unused ones go to the app as DISABLED.
constexpr int CHANNEL_SLOTS = 8;

ph::ChannelMsg channelAt(int i) {
  ph::ChannelMsg c = {};
  c.index = i;
  const mt::ChannelSettings *cs = meshChannelSettingsAt(i);
  if (!cs) {
    c.name = "";
    c.disabled = true;
    return c;
  }
  c.name = cs->name[0] ? cs->name : meshChannelName(i);
  c.psk = cs->psk;
  c.pskLen = cs->pskLen;
  c.uplink = c.downlink = meshOkToMqtt();
  return c;
}

size_t encodeChannel(int i, uint8_t *buf, size_t cap) {
  if (i < 0 || i >= CHANNEL_SLOTS) return 0;
  ph::ChannelMsg c = channelAt(i);
  uint8_t sub[96];
  size_t n = ph::channelMsg(c, sub, sizeof sub);
  return n ? ph::wrap(ph::FROM_CHANNEL, sub, n, buf, cap) : 0;
}

// Settings > Time zone as a POSIX TZ string (offsets are west-positive there).
void tzdefFromSettings(char *buf, size_t len) {
  int m = -settings.tzMinutes;
  char sign = m < 0 ? '-' : '+';
  m = abs(m);
  if (m % 60) snprintf(buf, len, "UTC%c%d:%02d", sign, m / 60, m % 60);
  else snprintf(buf, len, "UTC%c%d", sign, m / 60);
}

// The standard-time offset of a POSIX TZ string ("CST-8", "<+08>-8",
// "IST-5:30"); DST rules after it are ignored. False if it doesn't parse.
bool tzdefMinutes(const char *s, int &minutes) {
  if (*s == '<') {
    s = strchr(s, '>');
    if (!s) return false;
    s++;
  } else {
    while (isalpha((unsigned char)*s)) s++;
  }
  int sign = 1;
  if (*s == '+') s++;
  else if (*s == '-') {
    sign = -1;
    s++;
  }
  if (!isdigit((unsigned char)*s)) return false;
  char *end;
  long h = strtol(s, &end, 10), m = 0;
  if (*end == ':') m = strtol(end + 1, &end, 10);
  if (h > 14 || m > 59) return false;
  minutes = -sign * (int)(h * 60 + m);
  return true;
}

size_t configSub(uint32_t tag, uint8_t *out, size_t cap) {
  switch (tag) {
    case ph::CFG_DEVICE:
    {
      char tz[16];
      tzdefFromSettings(tz, sizeof tz);
      return ph::deviceConfigMsg(10800, tz, out, cap, meshRoleCode());  // node info every 3 h, as on the radio
    }
    case ph::CFG_POSITION: {
      uint32_t flags = settings.sharePos == SHARE_EXACT ? 0x81
                      : settings.sharePos == SHARE_APPROX ? 0x80
                                                          : 0;
      return ph::positionConfigMsg(900, settings.gpsMode != GPS_OFF, settings.fixedPos, flags, out, cap);
    }
    case ph::CFG_POWER:
      return ph::powerConfigMsg(AUTO_OFF_MIN[settings.autoOff] * 60, 60, out, cap);
    case ph::CFG_NETWORK:
      return ph::networkConfigMsg(true, "pool.ntp.org", out, cap);
    case ph::CFG_DISPLAY:
      return ph::displayConfigMsg(SCREEN_OFF_S[settings.screenOff], settings.flip,
                                  settings.wakeOnMotion, true, out, cap);
    case ph::CFG_LORA:
      return ph::loraConfigMsg(true, mt::PRESETS[settings.preset].code, mt::REGIONS[settings.region].code,
                               settings.freqSlot, settings.hopLimit, true, meshTxPower(), meshOkToMqtt(),
                               out, cap);
    case ph::CFG_BLUETOOTH:
      return ph::bluetoothConfigMsg(settings.bluetooth, 2 /*NO_PIN*/, out, cap);
    case ph::CFG_SECURITY:
    case ph::CFG_SESSIONKEY:
    case ph::CFG_DEVICE_UI:
      return 0;  // empty messages
    default:
      return 0;
  }
}

size_t encodeConfig(int i, uint8_t *buf, size_t cap) {
  uint8_t sub[96];
  size_t n = configSub((uint32_t)i, sub, sizeof sub);
  uint8_t c[104];
  size_t cn = ph::configMsg((uint32_t)i, n ? sub : nullptr, n, c, sizeof c);
  return cn ? ph::wrap(ph::FROM_CONFIG, c, cn, buf, cap) : 0;
}

size_t moduleSub(uint32_t tag, uint8_t *out, size_t cap) {
  if (tag == ph::MOD_TELEMETRY) return ph::telemetryModuleConfigMsg(3600, true, out, cap);
  return 0;  // the rest: empty (and most are excluded in the metadata)
}

size_t encodeModule(int i, uint8_t *buf, size_t cap) {
  uint8_t sub[48];
  size_t n = moduleSub((uint32_t)i, sub, sizeof sub);
  uint8_t c[56];
  size_t cn = ph::moduleConfigMsg((uint32_t)i, n ? sub : nullptr, n, c, sizeof c);
  return cn ? ph::wrap(ph::FROM_MODULE_CONFIG, c, cn, buf, cap) : 0;
}

size_t encodeComplete(uint8_t *buf, size_t cap) { return ph::wrapScalar(ph::FROM_CONFIG_COMPLETE, nonce, buf, cap); }

size_t encodeOwnNode(uint8_t *buf, size_t cap) {
  uint8_t u[64], p[32], m[48];
  char id[12];
  snprintf(id, sizeof id, "!%08lx", (unsigned long)meshNodeNum());
  size_t uLen = ph::userMsg(id, meshLongName(), meshShortName(), mt::HW_PRIVATE, u, sizeof u);
  size_t pLen = 0;
  double lat, lng;
  float alt;
  if (settings.sharePos != SHARE_OFF && meshOwnPosition(lat, lng, alt)) {
    const mt::ChannelSettings *cs0 = meshChannelSettingsAt(0);
    uint32_t bits = settings.sharePos == SHARE_EXACT ? 32
                   : (cs0 && cs0->precision && cs0->precision < 32 ? cs0->precision : 13);
    mt::Position pos = {};
    pos.hasLatLon = true;
    pos.lat = mt::truncateCoord((int32_t)lround(lat * 1e7), bits);
    pos.lon = mt::truncateCoord((int32_t)lround(lng * 1e7), bits);
    pos.hasAlt = settings.sharePos == SHARE_EXACT;
    pos.alt = lroundf(alt);
    pos.time = unixNow();
    pos.precision = bits;
    pos.source = settings.fixedPos ? 1 : 2;
    pLen = mt::positionEncode(pos, p, sizeof p);
  }
  const BatteryInfo &b = battery();
  size_t mLen = ph::deviceMetricsMsg(b.usb ? 101 : b.percent, b.cell, 0, 0, millis() / 1000, m, sizeof m);
  ph::NodeInfoMsg n = {};
  n.num = meshNodeNum();
  n.userSub = u;
  n.userSubLen = uLen;
  n.posSub = pLen ? p : nullptr;
  n.posSubLen = pLen;
  n.lastHeard = unixNow();
  n.metricsSub = m;
  n.metricsSubLen = mLen;
  n.hops = -1;  // the stock omits hops_away for our own node
  n.favorite = true;
  uint8_t sub[160];
  size_t sLen = ph::nodeInfoMsg(n, sub, sizeof sub);
  return sLen ? ph::wrap(ph::FROM_NODE_INFO, sub, sLen, buf, cap) : 0;
}

uint32_t nodeFingerprint(const MeshNode &n) {
  uint32_t h = 2166136261u;
  auto mix = [&](uint32_t v) {
    h ^= v;
    h *= 16777619u;
  };
  mix(n.heardTime);
  mix(n.hasUser ? 1 : 0);
  mix((uint32_t)n.hops);
  mix(n.battery);
  mix(n.hasPos ? 1 : 0);
  mix((uint32_t)n.lat);
  mix((uint32_t)n.lon);
  mix(n.channel);
  return h;
}

size_t encodeNode(int i, uint8_t *buf, size_t cap) {
  const MeshNode &n = meshNodeAt(i);
  uint8_t u[64], p[32], m[48];
  // A node whose node info we haven't heard yet gets the default names stock
  // nodes start with ("Meshtastic 1a2b" / "1a2b", hw model UNSET), as the
  // Android app shows them; the iOS app would otherwise show a blank. The real
  // names replace them when the node info arrives (the scan sees hasUser change).
  char id[12];
  snprintf(id, sizeof id, "!%08lx", (unsigned long)n.num);
  size_t uLen;
  if (n.hasUser) {
    uLen = ph::userMsg(id, n.longName, n.shortName, 0, u, sizeof u);
  } else {
    char longName[20], shortName[5];
    snprintf(shortName, sizeof shortName, "%04lx", (unsigned long)(n.num & 0xFFFF));
    snprintf(longName, sizeof longName, "Meshtastic %s", shortName);
    uLen = ph::userMsg(id, longName, shortName, 0, u, sizeof u);
  }
  size_t pLen = 0;
  if (n.hasPos) {
    mt::Position pos = {};
    pos.hasLatLon = true;
    pos.lat = n.lat;
    pos.lon = n.lon;
    pos.hasAlt = n.alt != 0;
    pos.alt = n.alt;
    pos.time = n.heardTime;
    pos.precision = 32;
    pLen = mt::positionEncode(pos, p, sizeof p);
  }
  size_t mLen = 0;
  if (n.battery) mLen = ph::deviceMetricsMsg(n.battery, n.voltage, 0, 0, 0, m, sizeof m);
  ph::NodeInfoMsg nm = {};
  nm.num = n.num;
  nm.userSub = uLen ? u : nullptr;
  nm.userSubLen = uLen;
  nm.posSub = pLen ? p : nullptr;
  nm.posSubLen = pLen;
  nm.snr = n.snr;
  nm.lastHeard = n.heardTime;
  nm.metricsSub = mLen ? m : nullptr;
  nm.metricsSubLen = mLen;
  nm.channel = n.channel;
  nm.viaMqtt = n.viaMqtt;
  nm.hops = n.hops;
  uint8_t sub[160];
  size_t sLen = ph::nodeInfoMsg(nm, sub, sizeof sub);
  return sLen ? ph::wrap(ph::FROM_NODE_INFO, sub, sLen, buf, cap) : 0;
}

size_t encodeQueueStatus(uint8_t *buf, size_t cap) {
  uint8_t free = 0, maxlen = 0;
  uint32_t oldest = 0;
  meshQueueStatus(&free, &maxlen, &oldest);
  ph::QueueStatusMsg q = {0, free, maxlen, oldest};
  uint8_t sub[24];
  size_t n = ph::queueStatusMsg(q, sub, sizeof sub);
  return n ? ph::wrap(ph::FROM_QUEUE_STATUS, sub, n, buf, cap) : 0;
}

// A MeshPacket back to the app (decoded oneof only): received messages,
// delivery updates, admin responses.
size_t encodePacket(const ph::PacketMsg &pm, uint8_t *buf, size_t cap) {
  uint8_t sub[300];
  size_t n = ph::packetMsg(pm, sub, sizeof sub);
  return n ? ph::wrap(ph::FROM_PACKET, sub, n, buf, cap) : 0;
}

// ---- the handshake ----

// What the cursor currently produces, without consuming it.
size_t cursorItem(uint8_t *buf, size_t cap) {
  switch (cur.step) {
    case HS::MyInfo: return encodeMyInfo(buf, cap);
    case HS::UIData: return encodeUiData(buf, cap);
    case HS::OwnNode: return encodeOwnNode(buf, cap);
    case HS::Metadata: return encodeMetadata(buf, cap);
    case HS::Channels: return encodeChannel(cur.i, buf, cap);
    case HS::Config: return encodeConfig(cur.i, buf, cap);
    case HS::ModuleConfig: return encodeModule(cur.i, buf, cap);
    case HS::Nodes:
      return cur.i < meshNodeCount() ? encodeNode(cur.i, buf, cap) : encodeComplete(buf, cap);
    default: return 0;
  }
}

void cursorNext() {
  switch (cur.step) {
    case HS::MyInfo: cur.step = HS::UIData; break;
    case HS::UIData: cur.step = HS::OwnNode; break;
    case HS::OwnNode:
      cur.step = nodesOnly ? HS::Nodes : HS::Metadata;
      if (nodesOnly) {
        memset(sent, 0, sizeof sent);
        sentCount = 0;
        cur.i = 0;
      }
      break;
    case HS::Metadata:
      cur.step = HS::Channels;
      break;
    case HS::Channels:
      cur.i++;
      if (cur.i >= CHANNEL_SLOTS) {
        cur.step = HS::Config;
        cur.i = 1;
      }
      break;
    case HS::Config:
      cur.i++;
      if (cur.i > 10) {
        cur.step = HS::ModuleConfig;
        cur.i = 1;
      }
      break;
    case HS::ModuleConfig:
      cur.i++;
      if (cur.i > 16) {
        // config_only still ends with the config_complete the app waits for:
        // run the Nodes phase empty (its last item is the config_complete)
        cur.step = HS::Nodes;
        if (configOnly) {
          cur.i = meshNodeCount();
        } else {
          cur.i = 0;
          memset(sent, 0, sizeof sent);
          sentCount = 0;
        }
      }
      break;
    case HS::Nodes:
      if (cur.i < meshNodeCount()) cur.i++;
      else cur.step = HS::Done;  // the config_complete was consumed
      break;
    default: break;
  }
}

void stepHandshake() {
  while (cur.step != HS::Done) {
    uint8_t buf[MSG_CAP];
    size_t n = cursorItem(buf, sizeof buf);
    if (!n) {  // something the encoder could not produce; skip on
      cursorNext();
      continue;
    }
    if (!pushOut(buf, n, OUT_RESERVE)) break;  // queue full: the same item goes out next call
    if (cur.step == HS::Nodes && cur.i < meshNodeCount()) {
      const MeshNode &nd = meshNodeAt(cur.i);
      if (sentCount < NODE_CAP) sent[sentCount++] = {nd.num, nodeFingerprint(nd)};
    }
    cursorNext();
  }
  if (cur.step == HS::Done)
    Serial.printf("Phone:   config sent to the app (%lu FromRadio items)\n", (unsigned long)fromRadioTotal);
}

void scanNodes() {
  for (int i = 0; i < meshNodeCount(); i++) {
    const MeshNode &n = meshNodeAt(i);
    uint32_t fp = nodeFingerprint(n);
    int j = -1;
    for (int k = 0; k < sentCount; k++)
      if (sent[k].num == n.num) {
        j = k;
        break;
      }
    bool changed = j < 0 || sent[j].fp != fp;
    if (!changed) continue;
    uint8_t buf[MSG_CAP];
    size_t len = encodeNode(i, buf, sizeof buf);
    if (!len || !pushOut(buf, len, OUT_RESERVE)) break;  // queue full: the rest waits for the next scan
    if (j < 0) {
      if (sentCount < NODE_CAP) sent[sentCount++] = {n.num, fp};
    } else {
      sent[j].fp = fp;
    }
  }
  for (int j = sentCount - 1; j >= 0; j--) {  // drop evicted nodes
    bool alive = false;
    for (int i = 0; i < meshNodeCount(); i++)
      if (meshNodeAt(i).num == sent[j].num) {
        alive = true;
        break;
      }
    if (!alive) sent[j] = sent[--sentCount];
  }
}

// ---- what the app sends ----

void trackPending(uint32_t id) {
  if (!id) return;
  for (int i = 0; i < PENDING_MAX; i++)
    if (!pending[i].id) {
      pending[i].id = id;
      return;
    }
  pending[0].id = id;  // full: recycle slot 0 (the approximate oldest)
}

void pushRoutingToPhone(uint32_t id, uint32_t error, uint8_t channel = 0) {
  uint8_t r[4] = {24, (uint8_t)error, 0, 0};  // Routing {error_reason}
  ph::PacketMsg pm = {};
  pm.from = pm.to = meshNodeNum();  // stock addresses delivery updates to the local node
  pm.id = localId++;
  pm.channel = channel;
  pm.rxTime = unixNow();
  pm.port = mt::PORT_ROUTING;
  pm.payload = r;
  pm.payloadLen = 2;
  pm.requestId = id;
  uint8_t buf[MSG_CAP];
  size_t n = encodePacket(pm, buf, sizeof buf);
  if (n) pushOut(buf, n);
}

void handleAdmin(const ph::ToRadioPacket &p);

void handlePhonePacket(const ph::ToRadioPacket &p) {
  uint32_t to = p.to ? p.to : MESH_BROADCAST;
  int ch = p.channel;
  if (ch >= meshChannelCount()) {
    pushRoutingToPhone(p.id ? p.id : 1, 6 /*NO_CHANNEL*/, p.channel ? p.channel : 0);
    Serial.printf("Phone:   send refused: no channel %u\n", (unsigned)p.channel);
    return;
  }
  if (p.port == mt::PORT_ADMIN) {
    handleAdmin(p);
    return;
  }
  uint32_t sentId = 0;
  if (!meshSendData(to, ch, p.id, p.port, p.payload, p.payloadLen, p.wantResponse, &sentId, p.wantAck)) {
    pushRoutingToPhone(p.id ? p.id : 1, meshActive() ? 7 /*TOO_LARGE*/ : 4 /*NO_INTERFACE*/, ch);
    Serial.printf("Phone:   send failed (mesh %s, queue full?)\n", meshStatus());
    return;
  }
  trackPending(p.id ? p.id : sentId);
  // As stock (MeshService::sendToMesh): a QueueStatus for every send, naming
  // the packet, res 0 = queued.
  uint8_t free = 0, maxlen = 0;
  uint32_t oldest = 0;
  meshQueueStatus(&free, &maxlen, &oldest);
  ph::QueueStatusMsg q = {0, free, maxlen, p.id ? p.id : sentId};
  uint8_t sub[24], buf[40];
  size_t qn = ph::queueStatusMsg(q, sub, sizeof sub);
  size_t bn = qn ? ph::wrap(ph::FROM_QUEUE_STATUS, sub, qn, buf, sizeof buf) : 0;
  if (bn) pushOut(buf, bn);
  char name[12];
  Serial.printf("Phone:   -> %s on %s (id %lu, port %lu, %u bytes)\n",
                to == MESH_BROADCAST ? "all" : meshNodeName(to, name, sizeof name),
                meshChannelName(ch), (unsigned long)sentId, (unsigned long)p.port, (unsigned)p.payloadLen);
}

char *idStr(uint32_t num, char *buf, size_t len) {
  snprintf(buf, len, "!%08lx", (unsigned long)num);
  return buf;
}

void adminReply(const ph::ToRadioPacket &p, const uint8_t *sub, size_t subLen) {
  ph::PacketMsg pm = {};
  pm.from = pm.to = meshNodeNum();  // the local client: the reply comes back over BLE
  pm.id = localId++;
  pm.channel = p.channel;
  pm.rxTime = unixNow();
  pm.port = mt::PORT_ADMIN;
  pm.payload = sub;
  pm.payloadLen = subLen;
  pm.requestId = p.id;  // the app matches admin responses on Data.request_id
  uint8_t buf[MSG_CAP];
  size_t n = encodePacket(pm, buf, sizeof buf);
  if (n) pushOut(buf, n);
}

uint32_t rebootAt = 0;  // reboot_seconds from the app, 0 = none

// LoRa settings from the app's radio screen (Config.lora): region, preset, hop
// limit and frequency slot. Custom modem settings (use_preset off) are not
// supported; the preset stays.
void applyLora(const ph::LoraSet &l) {
  int r = l.region ? mt::regionByCode(l.region) : -1;
  if (r > 0) settings.region = r;
  int pr = mt::presetByCode(l.preset);
  if (l.usePreset && pr >= 0) settings.preset = pr;
  if (!l.usePreset) Serial.println("Phone:   custom modem settings are not supported, keeping the preset");
  if (l.hopLimit >= 1 && l.hopLimit <= 7) settings.hopLimit = l.hopLimit;
  settings.freqSlot = l.channelNum > 255 ? 0 : l.channelNum;  // 0 = from the channel name, as stock
  Serial.printf("Phone:   app sets LoRa: %s %s, slot %u, hop limit %u\n", mt::REGIONS[settings.region].name,
                mt::PRESETS[settings.preset].name, settings.freqSlot, settings.hopLimit);
  settingsSave();
  meshApplySettings();
}

// Requests without a special response (the AdminMessage field number).
// Stock answers these with a plain ACK; what we can't do gets BAD_REQUEST.
void handleAdminOther(const ph::ToRadioPacket &p, const ph::AdminReq &a) {
  uint8_t r[16];
  size_t n = 0;
  uint32_t error = 0;  // NONE
  switch (a.field) {
    case 10:  // get_canned_message_module_messages: none
      n = ph::adminResponse(11, nullptr, 0, r, sizeof r);
      break;
    case 14:  // get_ringtone: none
      n = ph::adminResponse(15, nullptr, 0, r, sizeof r);
      break;
    case 16: {  // get_device_connection_status: Bluetooth { is_connected }
      static const uint8_t bt[] = {0x1A, 0x02, 0x18, 0x01};
      n = ph::adminResponse(17, bt, sizeof bt, r, sizeof r);
      break;
    }
    case 44:  // get_ui_config: no device UI config here
      n = ph::adminResponse(45, nullptr, 0, r, sizeof r);
      break;
    case 43: {  // set_time_only: the phone's clock (the GPS keeps it after)
      if (a.value > 1700000000u && (!clockValid() || clockFromMesh())) {
        struct timeval tv = {(time_t)a.value, 0};
        settimeofday(&tv, nullptr);
        clockResume();
        Serial.println("Phone:   clock set from the app");
      }
      break;
    }
    case 41: {  // set_fixed_position: Position (the app sends the phone's location)
      mt::Position pos;
      if (!a.sub || !mt::positionDecode(a.sub, a.subLen, pos) || !pos.hasLatLon) {
        error = 32;  // BAD_REQUEST
        break;
      }
      settings.fixedPos = true;
      settings.fixedLat = pos.lat;
      settings.fixedLon = pos.lon;
      settings.fixedAlt = pos.hasAlt ? pos.alt : 0;
      settingsSave();
      meshPositionChanged();
      Serial.printf("Phone:   app sets the fixed position %.5f, %.5f, %ld m\n", pos.lat / 1e7, pos.lon / 1e7,
                    (long)settings.fixedAlt);
      break;
    }
    case 42:  // remove_fixed_position: back to the GPS
      settings.fixedPos = false;
      settings.fixedLat = settings.fixedLon = settings.fixedAlt = 0;
      settingsSave();
      Serial.println("Phone:   app removes the fixed position");
      break;
    case 64:  // begin_edit_settings
      break;
    case 65:  // commit_edit_settings: each change is saved as it comes
      settingsSave();
      break;
    case 38: case 39: case 40: case 47: case 48: case 49:
      // remove node, favourite, ignore, mute: the app keeps these itself
      break;
    case 97:  // reboot_seconds (negative = cancel)
      rebootAt = (int32_t)a.value < 0 ? 0 : millis() + max(1u, a.value) * 1000 | 1;
      Serial.printf("Phone:   app asks for a reboot in %ld s\n", (long)(int32_t)a.value);
      break;
    default:
      Serial.printf("Phone:   admin request %lu not supported\n", (unsigned long)a.field);
      error = 32;  // BAD_REQUEST
      break;
  }
  if (n) adminReply(p, r, n);
  pushRoutingToPhone(p.id, error);
}

void handleAdmin(const ph::ToRadioPacket &p) {
  ph::AdminReq a;
  if (!ph::adminDecode(p.payload, p.payloadLen, a)) {
    Serial.println("Phone:   admin: malformed request");
    pushRoutingToPhone(p.id, 32 /*BAD_REQUEST*/);
    return;
  }
  if (a.kind == ph::ADM_OTHER) {
    handleAdminOther(p, a);
    return;
  }
  if (a.kind == ph::ADM_SET_CONFIG) {
    if (a.config == 6) {
      applyLora(a.lora);
      pushRoutingToPhone(p.id, 0 /*NONE*/);
    } else if (a.config == 1) {  // device: the iOS app sends its time zone on connect
      int minutes;
      if (a.tzdef[0] && tzdefMinutes(a.tzdef, minutes)) {
        if (minutes != settings.tzMinutes) {
          settings.tzMinutes = minutes;
          settingsSave();
        }
        Serial.printf("Phone:   app sets the time zone \"%s\" (UTC%+d min)\n", a.tzdef, minutes);
      } else {
        Serial.println("Phone:   app device config: only the time zone is used");
      }
      pushRoutingToPhone(p.id, 0 /*NONE*/);
    } else if (a.config == 2) {  // position: the fixed-position switch and the GPS mode
      if (a.fixedPosition >= 0) settings.fixedPos = a.fixedPosition;
      if (a.gpsMode >= 0) {  // ENABLED 1; DISABLED 0, NOT_PRESENT 2 -> Off
        uint8_t mode = a.gpsMode == 1 ? (settings.gpsMode == GPS_OFF ? GPS_AWAKE : settings.gpsMode) : GPS_OFF;
        if (mode != settings.gpsMode) {
          settings.gpsMode = mode;
          gpsPower(mode != GPS_OFF);
        }
      }
      settingsSave();
      meshPositionChanged();
      Serial.printf("Phone:   app sets position: %s, GPS %s\n", settings.fixedPos ? "fixed" : "from the GPS",
                    settings.gpsMode == GPS_OFF ? "off" : "on");
      pushRoutingToPhone(p.id, 0 /*NONE*/);
    } else {
      Serial.printf("Phone:   app config section %lu can't be changed here\n", (unsigned long)a.config);
      pushRoutingToPhone(p.id, 32 /*BAD_REQUEST*/);
    }
    return;
  }
  uint8_t r[200];
  size_t n = 0;
  switch (a.kind) {
    case ph::ADM_GET_CHANNEL: {
      // the app numbers channels 1..N (the stock subtracts one)
      // Every slot 0..7 answers (unused ones DISABLED, as stock), or the
      // app's channel sync waits on the missing replies.
      int idx = a.value ? (int)a.value - 1 : -1;
      if (idx >= 0 && idx < CHANNEL_SLOTS) n = ph::adminGetChannelResponse(channelAt(idx), r, sizeof r);
      break;
    }
    case ph::ADM_GET_OWNER: {
      char id[12];
      n = ph::adminGetOwnerResponse(idStr(meshNodeNum(), id, sizeof id), meshLongName(), meshShortName(),
                                    r, sizeof r);
      break;
    }
    case ph::ADM_GET_CONFIG: {  // the app's request is the 0-based ConfigType enum
      uint8_t sub[96];
      size_t sLen = configSub(a.value + 1, sub, sizeof sub);
      n = ph::adminGetConfigResponse(a.value + 1, sLen ? sub : nullptr, sLen, r, sizeof r);
      break;
    }
    case ph::ADM_GET_MODULE_CONFIG: {  // 0-based ModuleConfigType enum
      uint8_t sub[48];
      size_t sLen = moduleSub(a.value + 1, sub, sizeof sub);
      n = ph::adminGetModuleConfigResponse(a.value + 1, sLen ? sub : nullptr, sLen, r, sizeof r);
      break;
    }
    case ph::ADM_GET_DEVICE_METADATA:
      n = ph::adminGetDeviceMetadataResponse(metadata(), r, sizeof r);
      break;
    case ph::ADM_SET_OWNER:
      Serial.printf("Phone:   app renames the node \"%s\" / \"%s\"\n", a.longName, a.shortName);
      meshSetNames(a.longName, a.shortName);
      pushRoutingToPhone(p.id, 0 /*NONE*/);  // the app learns of the set from this local ACK
      return;
    case ph::ADM_SET_CHANNEL:
      Serial.printf("Phone:   app sets channel %lu \"%s\" (%lu-byte key)\n", (unsigned long)a.value,
                    a.channelName, (unsigned long)a.pskLen);
      if (meshSetChannelAt((int)a.value, a.channelName, a.psk, (uint8_t)a.pskLen))
        pushRoutingToPhone(p.id, 0 /*NONE*/);
      else
        pushRoutingToPhone(p.id, 8 /*NO_RESPONSE*/);
      return;
  }
  if (n) {
    adminReply(p, r, n);
    pushRoutingToPhone(p.id, 0 /*NONE*/);  // the app also expects a delivery status for admin writes
  }
}

void handleToRadio(const uint8_t *buf, size_t len) {
  ph::ToRadio tr;
  if (!ph::toRadioDecode(buf, len, tr)) {
    Serial.printf("Phone:   malformed ToRadio (%u bytes)\n", (unsigned)len);
    return;
  }
  switch (tr.kind) {
    case 2:  // want_config_id
      nonce = tr.nonce;
      nodesOnly = tr.nonce == NONCE_NODES_ONLY;
      configOnly = tr.nonce == NONCE_CONFIG_ONLY;
      cur = {};
      cur.step = nodesOnly ? HS::OwnNode : HS::MyInfo;
      clearOut();
      memset(sent, 0, sizeof sent);
      sentCount = 0;
      lastScanMs = millis();
      session = true;
      Serial.printf("Phone:   app wants the config (nonce %lu)\n", (unsigned long)tr.nonce);
      break;
    case 3:  // disconnect
      session = false;
      cur.step = HS::Done;
      Serial.println("Phone:   app disconnected");
      break;
    case 4:  // heartbeat
      if (tr.nonce == 1) {
        // the app's "nodeinfo ping": re-announce us over the air, as stock does
        Serial.println("Phone:   nodeinfo ping");
        meshAnnounce();
      } else {
        uint8_t buf[MSG_CAP];
        size_t n = encodeQueueStatus(buf, sizeof buf);
        if (n) pushOut(buf, n);
      }
      break;
    case 1:  // packet
      handlePhonePacket(tr.packet);
      break;
    default: break;
  }
}

// ---- mesh hooks (main loop) ----

void onMeshMessage(const MeshMessage &m) {
  if (!session) return;
  ph::PacketMsg pm = {};
  pm.from = m.from;
  pm.to = m.to;
  pm.id = m.id;
  pm.channel = m.channel;
  pm.rxTime = m.time;
  pm.snr = m.snr;
  pm.hopLimit = m.hops >= 0 ? (uint8_t)m.hops : 0;
  pm.port = mt::PORT_TEXT;
  pm.payload = (const uint8_t *)m.text;
  pm.payloadLen = strlen(m.text);
  uint8_t buf[MSG_CAP];
  size_t n = encodePacket(pm, buf, sizeof buf);
  if (n) pushOut(buf, n);
}

// A text message sent from the board itself (Mesh app, Bluetooth console, web
// page): the app gets a copy from us, as stock does (ccToPhone), so it shows
// in the conversation, and its delivery updates follow like the app's own.
void onMeshSent(const MeshMessage &m) {
  if (!session) return;
  ph::PacketMsg pm = {};
  pm.from = meshNodeNum();
  pm.to = m.to;
  pm.id = m.id;
  pm.channel = m.channel;
  pm.rxTime = m.time;
  pm.hopLimit = settings.hopLimit;
  pm.wantAck = m.to != MESH_BROADCAST;
  pm.port = mt::PORT_TEXT;
  pm.payload = (const uint8_t *)m.text;
  pm.payloadLen = strlen(m.text);
  uint8_t buf[MSG_CAP];
  size_t n = encodePacket(pm, buf, sizeof buf);
  if (n && pushOut(buf, n)) trackPending(m.id);
  Serial.printf("Phone:   copied our message %lu to the app\n", (unsigned long)m.id);
}

// An on-air routing response (the peer's ACK/NAK) goes to the app exactly as
// the stock firmware does it: the peer's packet, unchanged (its from / id /
// Data.request_id). This also settles the matching pending entry, so the
// status hook does not synthesize a second update.
void onRouting(const mt::Header &h, const mt::Data &d, float snr, uint8_t channel) {
  if (!session) return;
  for (int i = 0; i < PENDING_MAX; i++)
    if (pending[i].id == d.requestId) pending[i].id = 0;
  ph::PacketMsg pm = {};
  pm.from = h.from;
  pm.to = h.to;
  pm.id = h.id;
  pm.channel = channel;
  pm.rxTime = unixNow();
  pm.snr = snr;
  pm.hopLimit = h.hopLimit;
  pm.wantAck = h.wantAck;
  pm.port = d.port;
  pm.payload = d.payload;
  pm.payloadLen = d.payloadLen;
  pm.wantResponse = d.wantResponse;
  pm.requestId = d.requestId;
  uint8_t buf[MSG_CAP];
  size_t n = encodePacket(pm, buf, sizeof buf);
  if (n) pushOut(buf, n);
  Serial.printf("Phone:   routing from !%08lx: id %lu %s\n", (unsigned long)h.from,
                (unsigned long)h.id, d.requestId ? "reply" : "info");
}

void onStatus(uint32_t id, MsgStatus s) {
  // As stock: hearing our packet rebroadcast (Relayed) is an implicit ACK - the
  // app gets an ACK from us (error NONE) and shows it acknowledged; giving up
  // after the retries is MAX_RETRANSMIT. A DM's real ACK reaches the app as
  // the peer's routing packet (onRouting). Sent / Queued are not reported.
  if (s != MsgStatus::Failed && s != MsgStatus::Relayed) return;
  for (int i = 0; i < PENDING_MAX; i++) {
    if (pending[i].id != id) continue;
    pending[i].id = 0;
    if (s == MsgStatus::Relayed) {
      Serial.printf("Phone:   id %lu heard rebroadcast (implicit ACK)\n", (unsigned long)id);
      pushRoutingToPhone(id, 0 /*NONE*/);
    } else {
      Serial.printf("Phone:   id %lu not delivered\n", (unsigned long)id);
      pushRoutingToPhone(id, 5 /*MAX_RETRANSMIT*/);
    }
    break;
  }
}

}  // namespace

void phoneBegin() {
  meshOnMessage(onMeshMessage);
  meshOnStatus(onStatus);
  meshOnSent(onMeshSent);
  meshOnRouting(onRouting);
  Serial.println("Phone:   app protocol ready");
}

void phoneReset() {
  session = false;
  cur.step = HS::Done;
  cur.i = 0;
  clearOut();
  memset(sent, 0, sizeof sent);
  sentCount = 0;
  memset(pending, 0, sizeof pending);
}

bool phoneConnected() { return session; }

void phoneToRadioData(const uint8_t *buf, size_t len) { appendIn(buf, len); }
size_t phoneFromRadioPop(uint8_t *buf, size_t cap) { return popOut(buf, cap); }

uint32_t phoneFromRadioTotal() {
  portENTER_CRITICAL(&lock);
  uint32_t t = fromRadioTotal;
  portEXIT_CRITICAL(&lock);
  return t;
}

void phoneService() {
  static uint8_t rx[MSG_CAP];
  if (rebootAt && (int32_t)(millis() - rebootAt) >= 0) {
    Serial.println("Phone:   rebooting for the app");
    meshSave();
    historySave();
    restartToLauncher();
  }
  for (;;) {  // drain whatever the app wrote
    portENTER_CRITICAL(&lock);
    size_t n = 0;
    if (inCount) {
      int i = (inHead - inCount + 2 * IN_SLOTS) % IN_SLOTS;
      n = inLen[i];
      memcpy(rx, inBuf[i], n);
      inCount--;  // inHead (the next write slot) stays put
    }
    portEXIT_CRITICAL(&lock);
    if (!n) break;
    handleToRadio(rx, n);
  }
  if (session && cur.step != HS::Done) stepHandshake();
  if (session && cur.step == HS::Done) {
    uint32_t now = millis();
    if (now - lastScanMs >= NODE_SCAN_MS) {
      lastScanMs = now;
      scanNodes();
    }
  }
}
