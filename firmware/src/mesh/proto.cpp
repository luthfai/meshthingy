// Meshtastic over-the-air format (see meshproto.h).
#include "meshproto.h"

#include <math.h>
#include <string.h>

#ifdef ARDUINO
#include <mbedtls/aes.h>
#else
#include <AES.h>  // rweather Crypto, which Meshtastic itself uses (host tests)
#include <CTR.h>
#endif

namespace mt {

// ---- header ----

static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = v >> (8 * i);
}

static uint32_t get32(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void headerWrite(const Header &h, uint8_t *out) {
  put32(out, h.to);
  put32(out + 4, h.from);
  put32(out + 8, h.id);
  out[12] = (h.hopLimit & 7) | (h.wantAck ? 0x08 : 0) | (h.viaMqtt ? 0x10 : 0) | (h.hopStart & 7) << 5;
  out[13] = h.channel;
  out[14] = h.nextHop;
  out[15] = h.relayNode;
}

void headerRead(const uint8_t *in, Header &h) {
  h.to = get32(in);
  h.from = get32(in + 4);
  h.id = get32(in + 8);
  h.hopLimit = in[12] & 7;
  h.wantAck = in[12] & 0x08;
  h.viaMqtt = in[12] & 0x10;
  h.hopStart = in[12] >> 5;
  h.channel = in[13];
  h.nextHop = in[14];
  h.relayNode = in[15];
}

// ---- radio parameters ----

const Region REGIONS[] = {
    {"Not set", 0, 0, 0, 0, 0},
    {"US", 1, 902.0f, 928.0f, 100, 30},
    {"EU_433", 2, 433.0f, 434.0f, 10, 10},
    {"EU_868", 3, 869.4f, 869.65f, 10, 27},
    {"CN", 4, 470.0f, 510.0f, 100, 19},
    {"JP", 5, 920.5f, 923.5f, 100, 13},
    {"ANZ", 6, 915.0f, 928.0f, 100, 30},
    {"ANZ_433", 22, 433.05f, 434.79f, 100, 14},
    {"RU", 9, 868.7f, 869.2f, 100, 20},
    {"KR", 7, 920.0f, 923.0f, 100, 23},
    {"TW", 8, 920.0f, 925.0f, 100, 27},
    {"IN", 10, 865.0f, 867.0f, 100, 30},
    {"NZ_865", 11, 864.0f, 868.0f, 100, 36},
    {"TH", 12, 920.0f, 925.0f, 10, 27},
    {"UA_433", 14, 433.0f, 434.7f, 10, 10},
    {"UA_868", 15, 868.0f, 868.6f, 1, 14},
    {"MY_433", 16, 433.0f, 435.0f, 100, 20},
    {"MY_919", 17, 919.0f, 924.0f, 100, 27},
    {"SG_923", 18, 917.0f, 925.0f, 100, 20},
    {"PH_433", 19, 433.0f, 434.7f, 100, 10},
    {"PH_868", 20, 868.0f, 869.4f, 100, 14},
    {"PH_915", 21, 915.0f, 918.0f, 100, 24},
    {"KZ_433", 23, 433.075f, 434.775f, 100, 10},
    {"KZ_863", 24, 863.0f, 868.0f, 100, 30},
    {"NP_865", 25, 865.0f, 868.0f, 100, 30},
    {"BR_902", 26, 902.0f, 907.5f, 100, 30},
};
const int REGION_COUNT = sizeof REGIONS / sizeof REGIONS[0];

// Names as Meshtastic displays them; the default channel is named after its preset.
const Preset PRESETS[] = {
    {"LongFast", 0, 250.0f, 11, 5},   {"LongSlow", 1, 125.0f, 12, 8},   {"LongMod", 7, 125.0f, 11, 8},
    {"LongTurbo", 9, 500.0f, 11, 8},  {"MediumSlow", 3, 250.0f, 10, 5}, {"MediumFast", 4, 250.0f, 9, 5},
    {"ShortSlow", 5, 250.0f, 8, 5},   {"ShortFast", 6, 250.0f, 7, 5},   {"ShortTurbo", 8, 500.0f, 7, 5},
};
const int PRESET_COUNT = sizeof PRESETS / sizeof PRESETS[0];

static const uint8_t DEFAULT_PSK[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                        0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

bool keyFromPsk(const uint8_t *psk, size_t len, Key &out) {
  memset(&out, 0, sizeof out);
  if (len == 0 || (len == 1 && psk[0] == 0)) return true;  // no encryption
  if (len == 1) {
    memcpy(out.bytes, DEFAULT_PSK, 16);
    out.bytes[15] += psk[0] - 1;  // #1 is the default key itself
    out.len = 16;
    return true;
  }
  if (len > 32) return false;
  memcpy(out.bytes, psk, len);
  out.len = len <= 16 ? 16 : 32;
  return true;
}

static uint8_t xorHash(const uint8_t *p, size_t len) {
  uint8_t h = 0;
  for (size_t i = 0; i < len; i++) h ^= p[i];
  return h;
}

uint8_t channelHash(const char *name, const Key &key) {
  return xorHash((const uint8_t *)name, strlen(name)) ^ xorHash(key.bytes, key.len);
}

uint32_t djb2(const char *s) {
  uint32_t h = 5381;
  while (*s) h = (h << 5) + h + (uint8_t)*s++;
  return h;
}

int regionByCode(uint32_t code) {
  for (int i = 1; i < REGION_COUNT; i++)
    if (REGIONS[i].code == code) return i;
  return -1;
}

int presetByCode(uint32_t code) {
  for (int i = 0; i < PRESET_COUNT; i++)
    if (PRESETS[i].code == code) return i;
  return -1;
}

const Preset &usablePreset(const Region &r, const Preset &p) {
  return (r.end - r.start) < p.bwKHz / 1000 ? PRESETS[0] : p;
}

uint32_t slotCount(const Region &r, const Preset &preset) {
  const Preset &p = usablePreset(r, preset);
  uint32_t slots = floorf((r.end - r.start) / (p.bwKHz / 1000));
  return slots ? slots : 1;
}

// Same float arithmetic as Meshtastic's applyModemConfig(), so the slot matches.
float channelFrequency(const Region &r, const Preset &preset, const char *channelName, uint32_t slot) {
  const Preset &p = usablePreset(r, preset);
  float bw = p.bwKHz;
  uint32_t index = (slot ? slot - 1 : djb2(channelName)) % slotCount(r, p);
  return r.start + (bw / 2000) + (index * (bw / 1000));
}

uint32_t slotTimeMs(const Preset &p) {
  float symbolMs = (float)(1u << p.sf) / p.bwKHz;
  return (uint32_t)(2.5f * symbolMs + 0.2f + 0.4f + 7);
}

// ---- encryption ----

void crypt(const Key &key, uint32_t from, uint32_t id, uint8_t *buf, size_t len) {
  if (!key.len || !len) return;
  uint8_t nonce[16] = {0};
  put32(nonce, id);  // the id is a uint64 there: bytes 4..7 stay 0
  put32(nonce + 8, from);
#ifdef ARDUINO
  mbedtls_aes_context ctx;
  mbedtls_aes_init(&ctx);
  mbedtls_aes_setkey_enc(&ctx, key.bytes, key.len * 8);
  size_t offset = 0;
  uint8_t stream[16];
  mbedtls_aes_crypt_ctr(&ctx, len, &offset, nonce, stream, buf, buf);
  mbedtls_aes_free(&ctx);
#else
  if (key.len == 16) {
    CTR<AES128> ctr;
    ctr.setKey(key.bytes, 16);
    ctr.setIV(nonce, 16);
    ctr.setCounterSize(4);
    ctr.encrypt(buf, buf, len);
  } else {
    CTR<AES256> ctr;
    ctr.setKey(key.bytes, 32);
    ctr.setIV(nonce, 16);
    ctr.setCounterSize(4);
    ctr.encrypt(buf, buf, len);
  }
#endif
}

// ---- protobuf wire format ----

enum WireType : uint8_t { VARINT = 0, I64 = 1, LEN = 2, I32 = 5 };

namespace {

struct Writer {
  uint8_t *p, *end;
  bool ok = true;

  Writer(uint8_t *out, size_t cap) : p(out), end(out + cap) {}
  void byte(uint8_t b) {
    if (p < end) *p++ = b;
    else ok = false;
  }
  void varint(uint64_t v) {
    do {
      uint8_t b = v & 0x7F;
      v >>= 7;
      byte(v ? b | 0x80 : b);
    } while (v);
  }
  void tag(uint32_t field, WireType wt) { varint(field << 3 | wt); }
  void u32(uint32_t field, uint32_t v) {
    tag(field, VARINT);
    varint(v);
  }
  void i32(uint32_t field, int32_t v) {  // int32: negative values take 10 bytes
    tag(field, VARINT);
    varint((uint64_t)(int64_t)v);
  }
  void fixed32(uint32_t field, uint32_t v) {
    tag(field, I32);
    for (int i = 0; i < 4; i++) byte(v >> (8 * i));
  }
  void flt(uint32_t field, float f) {
    uint32_t v;
    memcpy(&v, &f, 4);
    fixed32(field, v);
  }
  void bytes(uint32_t field, const uint8_t *b, size_t len) {
    tag(field, LEN);
    varint(len);
    for (size_t i = 0; i < len; i++) byte(b[i]);
  }
  void str(uint32_t field, const char *s) { bytes(field, (const uint8_t *)s, strlen(s)); }
  size_t done(uint8_t *start) { return ok ? p - start : 0; }
};

struct Reader {
  const uint8_t *p, *end;
  bool ok = true;

  Reader(const uint8_t *buf, size_t len) : p(buf), end(buf + len) {}
  uint64_t varint() {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      if (p >= end) {
        ok = false;
        return 0;
      }
      uint8_t b = *p++;
      v |= (uint64_t)(b & 0x7F) << shift;
      if (!(b & 0x80)) return v;
    }
    ok = false;
    return v;
  }
  uint32_t fixed32() {
    if (end - p < 4) {
      ok = false;
      return 0;
    }
    uint32_t v = get32(p);
    p += 4;
    return v;
  }
  float flt() {
    uint32_t v = fixed32();
    float f;
    memcpy(&f, &v, 4);
    return f;
  }
  bool bytes(const uint8_t *&b, size_t &len) {
    uint64_t n = varint();
    if (!ok || n > (uint64_t)(end - p)) return ok = false;
    b = p;
    len = n;
    p += n;
    return true;
  }
  // Reads the next tag; false at the end or on a malformed buffer.
  bool next(uint32_t &field, uint8_t &wt) {
    if (!ok || p >= end) return false;
    uint64_t t = varint();
    field = t >> 3;
    wt = t & 7;
    return ok && field;
  }
  void skip(uint8_t wt) {
    const uint8_t *b;
    size_t len;
    switch (wt) {
      case VARINT: varint(); break;
      case I64:
        if (end - p >= 8) p += 8;
        else ok = false;
        break;
      case LEN: bytes(b, len); break;
      case I32: fixed32(); break;
      default: ok = false;
    }
  }
};

void copyStr(char *dst, size_t cap, const uint8_t *src, size_t len) {
  if (len >= cap) len = cap - 1;
  memcpy(dst, src, len);
  dst[len] = 0;
}

}  // namespace

bool dataDecode(const uint8_t *buf, size_t len, Data &d) {
  memset(&d, 0, sizeof d);
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    if (f == 1 && wt == VARINT) d.port = r.varint();
    else if (f == 2 && wt == LEN) r.bytes(d.payload, d.payloadLen);
    else if (f == 3 && wt == VARINT) d.wantResponse = r.varint();
    else if (f == 6 && wt == I32) d.requestId = r.fixed32();
    else if (f == 7 && wt == I32) d.replyId = r.fixed32();
    else if (f == 8 && wt == I32) d.emoji = r.fixed32();
    else if (f == 9 && wt == VARINT) {
      d.hasBitfield = true;
      d.bitfield = r.varint();
    } else r.skip(wt);
  }
  if (d.hasBitfield && (d.bitfield & 2)) d.wantResponse = true;
  // A wrong key decrypts to noise, which rarely parses and never has port 0
  return r.ok && d.port != 0;
}

size_t dataEncode(const Data &d, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, d.port);
  w.bytes(2, d.payload, d.payloadLen);
  if (d.wantResponse) w.u32(3, 1);
  if (d.requestId) w.fixed32(6, d.requestId);
  if (d.replyId) w.fixed32(7, d.replyId);
  if (d.emoji) w.fixed32(8, d.emoji);
  if (d.hasBitfield) w.u32(9, d.bitfield);
  return w.done(out);
}

bool userDecode(const uint8_t *buf, size_t len, User &u) {
  memset(&u, 0, sizeof u);
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  const uint8_t *b;
  size_t n;
  while (r.next(f, wt)) {
    if (f == 1 && wt == LEN && r.bytes(b, n)) copyStr(u.id, sizeof u.id, b, n);
    else if (f == 2 && wt == LEN && r.bytes(b, n)) copyStr(u.longName, sizeof u.longName, b, n);
    else if (f == 3 && wt == LEN && r.bytes(b, n)) copyStr(u.shortName, sizeof u.shortName, b, n);
    else if (f == 5 && wt == VARINT) u.hwModel = r.varint();
    else if (f == 7 && wt == VARINT) u.role = r.varint();
    else if (f == 8 && wt == LEN && r.bytes(b, n)) u.hasPublicKey = n > 0;
    else r.skip(wt);
  }
  return r.ok;
}

size_t userEncode(const User &u, const uint8_t mac[6], uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.str(1, u.id);
  w.str(2, u.longName);
  w.str(3, u.shortName);
  w.bytes(4, mac, 6);  // deprecated, still sent by stock firmware
  w.u32(5, u.hwModel);
  if (u.role) w.u32(7, u.role);
  return w.done(out);
}

bool positionDecode(const uint8_t *buf, size_t len, Position &p) {
  memset(&p, 0, sizeof p);
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  bool lat = false, lon = false;
  while (r.next(f, wt)) {
    if (f == 1 && wt == I32) {
      p.lat = (int32_t)r.fixed32();
      lat = true;
    } else if (f == 2 && wt == I32) {
      p.lon = (int32_t)r.fixed32();
      lon = true;
    } else if (f == 3 && wt == VARINT) {
      p.alt = (int32_t)r.varint();
      p.hasAlt = true;
    } else if (f == 4 && wt == I32) p.time = r.fixed32();
    else if (f == 5 && wt == VARINT) p.source = r.varint();
    else if (f == 23 && wt == VARINT) p.precision = r.varint();
    else r.skip(wt);
  }
  p.hasLatLon = lat && lon && (p.lat || p.lon);
  return r.ok;
}

size_t positionEncode(const Position &p, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.fixed32(1, (uint32_t)p.lat);
  w.fixed32(2, (uint32_t)p.lon);
  if (p.hasAlt) w.i32(3, p.alt);
  if (p.time) w.fixed32(4, p.time);
  w.u32(5, p.source ? p.source : 2);  // location_source, LOC_INTERNAL unless given
  w.u32(23, p.precision);
  return w.done(out);
}

int32_t truncateCoord(int32_t v, uint32_t bits) {
  if (bits == 0 || bits >= 32) return v;
  uint32_t u = (uint32_t)v & (UINT32_MAX << (32 - bits));
  return (int32_t)(u + (1u << (31 - bits)));
}

static void deviceMetricsDecode(Reader sub, Telemetry &t) {
  uint32_t f;
  uint8_t wt;
  while (sub.next(f, wt)) {
    if (f == 1 && wt == VARINT) {
      t.battery = sub.varint();
      t.hasBattery = true;
    } else if (f == 2 && wt == I32) {
      t.voltage = sub.flt();
      t.hasVoltage = true;
    } else if (f == 3 && wt == I32) t.chUtil = sub.flt();
    else if (f == 4 && wt == I32) t.airUtilTx = sub.flt();
    else if (f == 5 && wt == VARINT) t.uptime = sub.varint();
    else sub.skip(wt);
  }
}

static void envMetricsDecode(Reader sub, Telemetry &t) {
  uint32_t f;
  uint8_t wt;
  while (sub.next(f, wt)) {
    if (f == 1 && wt == I32) t.temperature = sub.flt();
    else if (f == 2 && wt == I32) t.humidity = sub.flt();
    else if (f == 3 && wt == I32) t.pressure = sub.flt();
    else sub.skip(wt);
  }
}

bool telemetryDecode(const uint8_t *buf, size_t len, Telemetry &t) {
  memset(&t, 0, sizeof t);
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  const uint8_t *b;
  size_t n;
  while (r.next(f, wt)) {
    if (f == 1 && wt == I32) t.time = r.fixed32();
    else if (f == 2 && wt == LEN && r.bytes(b, n)) {
      t.hasDevice = true;
      deviceMetricsDecode(Reader(b, n), t);
    } else if (f == 3 && wt == LEN && r.bytes(b, n)) {
      t.hasEnv = true;
      envMetricsDecode(Reader(b, n), t);
    } else r.skip(wt);
  }
  return r.ok;
}

size_t telemetryEncode(const Telemetry &t, uint8_t *out, size_t cap) {
  uint8_t sub[48];
  Writer s(sub, sizeof sub);
  if (t.hasDevice) {
    if (t.hasBattery) s.u32(1, t.battery);
    if (t.hasVoltage) s.flt(2, t.voltage);
    s.flt(3, t.chUtil);
    s.flt(4, t.airUtilTx);
    s.u32(5, t.uptime);
  } else {
    s.flt(1, t.temperature);
    s.flt(2, t.humidity);
    s.flt(3, t.pressure);
  }
  size_t subLen = s.done(sub);
  Writer w(out, cap);
  if (t.time) w.fixed32(1, t.time);
  w.bytes(t.hasDevice ? 2 : 3, sub, subLen);
  return w.done(out);
}

size_t routingAckEncode(uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(3, 0);  // error_reason NONE: a oneof member, so it's sent even as 0
  return w.done(out);
}

bool routingDecode(const uint8_t *buf, size_t len, uint32_t &errorReason) {
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  errorReason = 0;
  while (r.next(f, wt)) {
    if (f == 3 && wt == VARINT) errorReason = r.varint();
    else r.skip(wt);
  }
  return r.ok;
}

// ---- base64, channel set links ----

static int base64Value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

int base64Decode(const char *in, uint8_t *out, size_t cap) {
  uint32_t bits = 0;
  int count = 0;
  size_t n = 0;
  for (; *in && *in != '='; in++) {
    int v = base64Value(*in);
    if (v < 0) return -1;
    bits = bits << 6 | v;
    count += 6;
    if (count >= 8) {
      count -= 8;
      if (n >= cap) return -1;
      out[n++] = bits >> count;
    }
  }
  return n;
}

size_t base64Encode(const uint8_t *in, size_t len, char *out, size_t cap) {
  static const char *ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < len; i += 3) {
    uint32_t v = in[i] << 16 | (i + 1 < len ? in[i + 1] << 8 : 0) | (i + 2 < len ? in[i + 2] : 0);
    for (int k = 0; k < 4; k++) {
      if (o + 1 >= cap) break;
      out[o++] = k <= 1 || i + k <= len ? ALPHABET[v >> (18 - 6 * k) & 63] : '=';
    }
  }
  out[o] = 0;
  return o;
}

static bool channelDecode(Reader r, ChannelSettings &c) {
  memset(&c, 0, sizeof c);
  uint32_t f;
  uint8_t wt;
  const uint8_t *b;
  size_t n;
  while (r.next(f, wt)) {
    if (f == 2 && wt == LEN && r.bytes(b, n)) {
      if (n > sizeof c.psk) return false;
      memcpy(c.psk, b, n);
      c.pskLen = n;
    } else if (f == 3 && wt == LEN && r.bytes(b, n)) {
      if (n >= sizeof c.name) return false;
      copyStr(c.name, sizeof c.name, b, n);
    } else if (f == 7 && wt == LEN && r.bytes(b, n)) {  // ModuleSettings
      Reader m(b, n);
      uint32_t g;
      uint8_t wt2;
      while (m.next(g, wt2)) {
        if (g == 1 && wt2 == VARINT) c.precision = m.varint();
        else m.skip(wt2);
      }
    } else {
      r.skip(wt);
    }
  }
  return r.ok;
}

bool channelSetFromUrl(const char *url, ChannelSet &out) {
  memset(&out, 0, sizeof out);
  const char *hash = strchr(url, '#');
  const char *b64 = hash ? hash + 1 : url;
  uint8_t buf[600];
  int len = base64Decode(b64, buf, sizeof buf);
  if (len <= 0) return false;
  Reader r(buf, len);
  uint32_t f;
  uint8_t wt;
  const uint8_t *b;
  size_t n;
  while (r.next(f, wt)) {
    if (f == 1 && wt == LEN && r.bytes(b, n)) {
      if (out.count >= MAX_CHANNELS || !channelDecode(Reader(b, n), out.channels[out.count])) return false;
      out.count++;
    } else if (f == 2 && wt == LEN && r.bytes(b, n)) {  // Config.LoRaConfig
      out.hasLora = true;
      Reader l(b, n);
      uint32_t g;
      uint8_t wt2;
      while (l.next(g, wt2)) {
        if (wt2 != VARINT) l.skip(wt2);
        else if (g == 2) out.preset = l.varint();
        else if (g == 7) out.region = l.varint();
        else if (g == 8) out.hopLimit = l.varint();
        else if (g == 11) out.slot = l.varint();
        else if (g == 105) out.okToMqtt = l.varint();
        else l.varint();
      }
    } else {
      r.skip(wt);
    }
  }
  return r.ok && out.count > 0;
}

}  // namespace mt
