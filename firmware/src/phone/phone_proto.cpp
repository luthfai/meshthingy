// The Meshtastic phone-app wire format (see phone_proto.h).
#include "phone_proto.h"

#include <string.h>

namespace ph {

namespace {

constexpr uint8_t VARINT = 0, I64 = 1, LEN = 2, I32 = 5;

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
  void tag(uint32_t field, uint8_t wt) { varint((uint64_t)field << 3 | wt); }
  void u32(uint32_t field, uint32_t v) {
    if (!v) return;
    tag(field, VARINT);
    varint(v);
  }
  void i32(uint32_t field, int32_t v) {
    if (!v) return;
    tag(field, VARINT);
    varint((uint64_t)(int64_t)v);
  }
  void truth(uint32_t field, bool b) {
    if (!b) return;
    tag(field, VARINT);
    varint(1);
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
      if (p >= end) return ok = false, 0;
      uint8_t b = *p++;
      v |= (uint64_t)(b & 0x7F) << shift;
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
  bool bytes(const uint8_t *&b, size_t &len) {
    uint64_t n = varint();
    if (!ok || n > (uint64_t)(end - p)) return ok = false;
    b = p;
    len = n;
    p += n;
    return true;
  }
  bool next(uint32_t &field, uint8_t &wt) {
    if (!ok || p >= end) return false;
    uint64_t t = varint();
    field = (uint32_t)(t >> 3);
    wt = (uint8_t)(t & 7);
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
  void copyStr(char *dst, size_t cap, const uint8_t *src, size_t len) {
    if (len >= cap) len = cap - 1;
    memcpy(dst, src, len);
    dst[len] = 0;
  }
};

}  // namespace

size_t myInfoMsg(const MyInfo &m, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, m.nodeNum);
  w.u32(8, m.rebootCount);
  w.u32(11, m.minAppVersion);
  w.str(13, m.pioEnv);
  w.u32(15, m.nodedbCount);
  return w.done(out);
}

size_t nodeInfoMsg(const NodeInfoMsg &n, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, n.num);
  // Optional sub-messages: omit them when absent. An empty one still means
  // "present" to the app (an empty user = a blank name instead of the app's
  // "Meshtastic xxxx" placeholder, an empty position = 0, 0).
  if (n.userSubLen) w.bytes(2, n.userSub, n.userSubLen);
  if (n.posSubLen) w.bytes(3, n.posSub, n.posSubLen);
  w.flt(4, n.snr);
  w.u32(5, n.lastHeard);
  if (n.metricsSubLen) w.bytes(6, n.metricsSub, n.metricsSubLen);
  w.u32(7, n.channel);
  w.truth(8, n.viaMqtt);
  if (n.hops >= 0) w.u32(9, (uint32_t)n.hops);
  w.truth(10, n.favorite);
  return w.done(out);
}

size_t deviceMetricsMsg(uint32_t batteryLevel, float voltage, float chUtil, float airUtilTx,
                        uint32_t uptime, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, batteryLevel);
  w.flt(2, voltage);
  w.flt(3, chUtil);
  w.flt(4, airUtilTx);
  w.u32(5, uptime);
  return w.done(out);
}

size_t metadataMsg(const MetadataMsg &m, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.str(1, m.firmwareVersion);
  w.u32(2, 24);  // device state version, as of Meshtastic 2.7
  w.truth(3, true);  // can shutdown (power hold)
  w.truth(4, true);  // wifi
  w.truth(5, true);  // bluetooth
  // role 7 = CLIENT (0, the default, so not written)
  w.u32(8, m.positionFlags);
  w.u32(9, 255);  // HardwareModel PRIVATE_HW
  w.u32(12, m.excludedModules);
  return w.done(out);
}

size_t channelMsg(const ChannelMsg &c, uint8_t *out, size_t cap) {
  uint8_t s[96];
  Writer sw(s, sizeof s);
  sw.bytes(2, c.psk, c.pskLen);
  sw.str(3, c.name);
  sw.fixed32(4, (uint32_t)(c.index < 0 ? 0 : c.index));
  sw.truth(5, c.uplink);
  sw.truth(6, c.downlink);
  size_t sLen = sw.done(s);
  Writer w(out, cap);
  w.i32(1, c.index);
  w.bytes(2, s, sLen);
  if (!c.disabled) w.u32(3, c.index == 0 ? 1 : 2);  // PRIMARY / SECONDARY (DISABLED = 0, omitted)
  return w.done(out);
}

size_t dataMsg(uint32_t port, const uint8_t *payload, size_t payloadLen, bool wantResponse,
               uint32_t requestId, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, port);
  w.bytes(2, payload, payloadLen);
  w.truth(3, wantResponse);
  w.u32(6, requestId);
  return w.done(out);
}

size_t packetMsg(const PacketMsg &p, uint8_t *out, size_t cap) {
  uint8_t dbuf[280];
  size_t dLen = dataMsg(p.port, p.payload, p.payloadLen, p.wantResponse, p.requestId, dbuf, sizeof dbuf);
  Writer w(out, cap);
  w.fixed32(1, p.from);
  w.fixed32(2, p.to);
  w.u32(3, p.channel);
  w.bytes(4, dbuf, dLen);  // decoded
  w.fixed32(6, p.id);
  w.u32(7, p.rxTime);
  w.flt(8, p.snr);
  w.u32(9, p.hopLimit);
  w.truth(10, p.wantAck);
  w.truth(14, p.viaMqtt);
  return w.done(out);
}

size_t queueStatusMsg(const QueueStatusMsg &q, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.i32(1, q.res);
  w.u32(2, q.free);
  w.u32(3, q.maxlen);
  w.u32(4, q.meshPacketId);
  return w.done(out);
}

size_t deviceConfigMsg(uint32_t nodeInfoSecs, const char *tzdef, uint8_t *out, size_t cap, uint32_t role) {
  Writer w(out, cap);
  if (role) w.u32(1, role);  // 0 = CLIENT, the default; is_managed (9) stays false
  w.u32(7, nodeInfoSecs);
  if (tzdef && *tzdef) w.str(11, tzdef);
  w.truth(12, true);  // no LED heartbeat
  return w.done(out);
}

size_t positionConfigMsg(uint32_t broadcastSecs, bool gpsEnabled, bool fixedPosition, uint32_t flags,
                         uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, broadcastSecs);
  w.truth(3, fixedPosition);
  w.truth(4, gpsEnabled);
  w.u32(5, 1);  // gps update interval, seconds
  w.u32(6, 30);  // seconds to look for a fix
  w.u32(7, flags);
  w.u32(13, gpsEnabled ? 1 : 0);  // gps_mode ENABLED / DISABLED (Settings > GPS Off)
  return w.done(out);
}

size_t powerConfigMsg(uint32_t shutdownAfterSecs, uint32_t lsSecs, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.truth(1, true);  // power saving (light sleep)
  w.u32(2, shutdownAfterSecs);
  w.u32(7, lsSecs);
  return w.done(out);
}

size_t networkConfigMsg(bool wifiEnabled, const char *ntpServer, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.truth(1, wifiEnabled);
  w.str(5, ntpServer);
  return w.done(out);
}

size_t displayConfigMsg(uint32_t screenOnSecs, bool flip, bool wakeOnMotion, bool longName,
                        uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(1, screenOnSecs);
  w.truth(5, flip);
  w.truth(10, wakeOnMotion);
  w.truth(13, longName);
  return w.done(out);
}

size_t loraConfigMsg(bool usePreset, uint32_t preset, uint32_t region, uint32_t channelNum,
                     uint32_t hopLimit, bool txEnabled, int32_t txPower, bool okToMqtt,
                     uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.truth(1, usePreset);
  w.u32(2, preset);
  w.u32(7, region);
  w.u32(8, hopLimit);
  w.truth(9, txEnabled);
  w.i32(10, txPower);
  w.u32(11, channelNum);
  w.truth(105, okToMqtt);
  return w.done(out);
}

size_t bluetoothConfigMsg(bool enabled, uint32_t mode, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.truth(1, enabled);
  w.u32(2, mode);
  return w.done(out);
}

size_t telemetryModuleConfigMsg(uint32_t deviceIntervalSecs, bool deviceEnabled, uint8_t *out,
                                size_t cap) {
  Writer w(out, cap);
  w.u32(1, deviceIntervalSecs);
  w.truth(14, deviceEnabled);
  return w.done(out);
}

size_t wrap(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.bytes(tag, sub, subLen);
  return w.done(out);
}

size_t wrapScalar(uint32_t tag, uint32_t value, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.u32(tag, value);
  return w.done(out);
}

size_t configMsg(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  // The stock Config / ModuleConfig messages have no id field: the selected
  // oneof payload IS the field (device = 1 ... device_ui = 10; mqtt = 1 ...
  // tak = 16). An empty oneof (e.g. sessionkey) is the tag with length 0.
  w.bytes(tag, sub, subLen);
  return w.done(out);
}

size_t moduleConfigMsg(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap) {
  return configMsg(tag, sub, subLen, out, cap);  // same shape: oneof at the type's field
}

bool toRadioDecode(const uint8_t *buf, size_t len, ToRadio &out) {
  Reader r(buf, len);
  out = {};
  bool saw = false;
  uint32_t f, f2, f3;
  uint8_t wt, wt2, wt3;
  while (r.next(f, wt)) {
    switch (f) {
      case 1: {  // MeshPacket
        const uint8_t *sub;
        size_t subLen;
        if (!r.bytes(sub, subLen)) return false;
        Reader m(sub, subLen);
        ToRadioPacket &pk = out.packet;
        pk.from = 0, pk.to = 0, pk.id = 0, pk.channel = 0, pk.hopLimit = 0;
        while (m.next(f2, wt2)) {
          switch (f2) {
            case 1: pk.from = m.fixed32(); break;
            case 2: pk.to = m.fixed32(); break;
            case 3: pk.channel = (uint8_t)m.varint(); break;
            case 4: {  // decoded Data
              const uint8_t *d;
              size_t dLen;
              if (!m.bytes(d, dLen)) return false;
              Reader x(d, dLen);
              while (x.next(f3, wt3)) {
                switch (f3) {
                  case 1: pk.port = (uint32_t)x.varint(); break;
                  case 2:
                    if (!x.bytes(pk.payload, pk.payloadLen)) return false;
                    break;
                  case 3: pk.wantResponse = x.varint() != 0; break;
                  default: x.skip(wt3); break;
                }
                if (!x.ok) return false;
              }
              break;
            }
            case 6: pk.id = m.fixed32(); break;
            case 9: pk.hopLimit = (uint8_t)m.varint(); break;
            case 10: pk.wantAck = m.varint() != 0; break;
            default: m.skip(wt2); break;
          }
          if (!m.ok) return false;
        }
        if (pk.payloadLen == 0 && pk.port == 0) return false;  // not a send we can act on
        out.kind = 1;
        saw = true;
        break;
      }
      case 3: out.kind = 2; out.nonce = (uint32_t)r.varint(); saw = true; break;
      case 4: out.kind = 3; r.varint(); saw = true; break;
      case 7: {  // Heartbeat
        const uint8_t *sub;
        size_t subLen;
        if (!r.bytes(sub, subLen)) return false;
        Reader h(sub, subLen);
        while (h.next(f2, wt2)) {
          if (f2 == 1) out.nonce = (uint32_t)h.varint();
          else h.skip(wt2);
          if (!h.ok) return false;
        }
        out.kind = 4;
        saw = true;
        break;
      }
      default: r.skip(wt); break;
    }
    if (!r.ok) return false;
  }
  return saw;
}

bool adminDecode(const uint8_t *buf, size_t len, AdminReq &out) {
  Reader r(buf, len);
  out = {};
  out.fixedPosition = out.gpsMode = -1;
  uint32_t f, f2, f3;
  uint8_t wt, wt2, wt3;
  while (r.next(f, wt)) {
    switch (f) {
      case 1: out.kind = ADM_GET_CHANNEL; out.value = (uint32_t)r.varint(); break;
      case 3: out.kind = ADM_GET_OWNER; r.varint(); break;
      case 5: out.kind = ADM_GET_CONFIG; out.value = (uint32_t)r.varint(); break;
      case 7: out.kind = ADM_GET_MODULE_CONFIG; out.value = (uint32_t)r.varint(); break;
      case 12: out.kind = ADM_GET_DEVICE_METADATA; r.varint(); break;
      case 34: {  // set_config: Config { oneof }
        const uint8_t *sub;
        size_t subLen;
        if (!r.bytes(sub, subLen)) return false;
        Reader c(sub, subLen);
        while (c.next(f2, wt2)) {
          if (f2 == 1 && wt2 == LEN) {  // device: only tzdef is used
            const uint8_t *db;
            size_t dLen;
            if (!c.bytes(db, dLen)) return false;
            Reader d(db, dLen);
            while (d.next(f3, wt3)) {
              const uint8_t *s;
              size_t sLen;
              if (f3 == 11 && wt3 == LEN && d.bytes(s, sLen)) r.copyStr(out.tzdef, sizeof out.tzdef, s, sLen);
              else d.skip(wt3);
              if (!d.ok) return false;
            }
          } else if (f2 == 2 && wt2 == LEN) {  // position: fixed_position, gps_mode
            const uint8_t *pb;
            size_t pLen;
            if (!c.bytes(pb, pLen)) return false;
            Reader q(pb, pLen);
            while (q.next(f3, wt3)) {
              if (wt3 != VARINT) q.skip(wt3);
              else if (f3 == 3) out.fixedPosition = q.varint() != 0;
              else if (f3 == 13) out.gpsMode = (int)q.varint();
              else q.skip(wt3);
              if (!q.ok) return false;
            }
          } else if (f2 == 6 && wt2 == LEN) {  // lora
            const uint8_t *lb;
            size_t lLen;
            if (!c.bytes(lb, lLen)) return false;
            Reader l(lb, lLen);
            while (l.next(f3, wt3)) {
              if (wt3 != VARINT) l.skip(wt3);
              else if (f3 == 1) out.lora.usePreset = l.varint() != 0;
              else if (f3 == 2) out.lora.preset = (uint32_t)l.varint();
              else if (f3 == 7) out.lora.region = (uint32_t)l.varint();
              else if (f3 == 8) out.lora.hopLimit = (uint32_t)l.varint();
              else if (f3 == 11) out.lora.channelNum = (uint32_t)l.varint();
              else l.skip(wt3);
              if (!l.ok) return false;
            }
          } else {
            c.skip(wt2);
          }
          if (!c.ok) return false;
          out.config = f2;  // the section (the oneof has exactly one)
        }
        out.kind = ADM_SET_CONFIG;
        break;
      }
      case 32: {  // set_owner: User
        const uint8_t *sub;
        size_t subLen;
        if (!r.bytes(sub, subLen)) return false;
        Reader u(sub, subLen);
        while (u.next(f2, wt2)) {
          const uint8_t *s;
          size_t sLen;
          if (f2 == 2 && u.bytes(s, sLen)) r.copyStr(out.longName, sizeof out.longName, s, sLen);
          else if (f2 == 3 && u.bytes(s, sLen)) r.copyStr(out.shortName, sizeof out.shortName, s, sLen);
          else u.skip(wt2);
          if (!u.ok) return false;
        }
        out.kind = ADM_SET_OWNER;
        break;
      }
      case 33: {  // set_channel: Channel
        const uint8_t *sub;
        size_t subLen;
        if (!r.bytes(sub, subLen)) return false;
        Reader c(sub, subLen);
        while (c.next(f2, wt2)) {
          if (f2 == 1) out.value = (uint32_t)c.varint();  // index (int32; we store it unsigned)
          else if (f2 == 2) {  // ChannelSettings
            const uint8_t *ss;
            size_t ssLen;
            if (!c.bytes(ss, ssLen)) return false;
            Reader s(ss, ssLen);
            while (s.next(f3, wt3)) {
              const uint8_t *b;
              size_t bLen;
              if (f3 == 2 && s.bytes(b, bLen)) {
                out.psk = b;
                out.pskLen = bLen;
              } else if (f3 == 3 && s.bytes(b, bLen)) r.copyStr(out.channelName,
                                                                 sizeof out.channelName, b, bLen);
              else s.skip(wt3);
              if (!s.ok) return false;
            }
          } else c.skip(wt2);
          if (!c.ok) return false;
        }
        out.kind = ADM_SET_CHANNEL;
        break;
      }
      case 101: r.skip(wt); continue;  // session_passkey: not a request
      default:
        // Anything else: the caller answers per field (ACK, an empty
        // response, or BAD_REQUEST). Keep a scalar value (time, seconds).
        out.kind = ADM_OTHER;
        if (wt == VARINT) out.value = (uint32_t)r.varint();
        else if (wt == I32) out.value = r.fixed32();
        else if (wt == LEN) r.bytes(out.sub, out.subLen);
        else r.skip(wt);
        break;
    }
    if (!r.ok) return false;
    if (!out.field) out.field = f;
  }
  return out.kind != 0;
}

size_t adminResponse(uint32_t field, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.bytes(field, sub, subLen);
  return w.done(out);
}

size_t adminGetChannelResponse(const ChannelMsg &c, uint8_t *out, size_t cap) {
  uint8_t s[96];
  size_t n = channelMsg(c, s, sizeof s);
  Writer w(out, cap);
  w.bytes(2, s, n);  // get_channel_response
  return w.done(out);
}

size_t userMsg(const char *id, const char *longName, const char *shortName, uint32_t hwModel,
               uint8_t *out, size_t cap) {
  Writer w(out, cap);
  w.str(1, id);
  w.str(2, longName);
  w.str(3, shortName);
  w.u32(5, hwModel);
  return w.done(out);
}

size_t adminGetOwnerResponse(const char *id, const char *longName, const char *shortName,
                             uint8_t *out, size_t cap) {
  uint8_t s[96];
  size_t n = userMsg(id, longName, shortName, 255, s, sizeof s);
  Writer w(out, cap);
  w.bytes(4, s, n);  // get_owner_response
  return w.done(out);
}

size_t adminGetConfigResponse(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out,
                              size_t cap) {
  uint8_t s[128];
  size_t n = configMsg(tag, sub, subLen, s, sizeof s);
  Writer w(out, cap);
  w.bytes(6, s, n);  // get_config_response
  return w.done(out);
}

size_t adminGetModuleConfigResponse(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out,
                                    size_t cap) {
  uint8_t s[96];
  size_t n = moduleConfigMsg(tag, sub, subLen, s, sizeof s);
  Writer w(out, cap);
  w.bytes(8, s, n);  // get_module_config_response
  return w.done(out);
}

size_t adminGetDeviceMetadataResponse(const MetadataMsg &m, uint8_t *out, size_t cap) {
  uint8_t s[96];
  size_t n = metadataMsg(m, s, sizeof s);
  Writer w(out, cap);
  w.bytes(13, s, n);  // get_device_metadata_response
  return w.done(out);
}

}  // namespace ph
