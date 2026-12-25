#pragma once

// The Meshtastic phone-app wire format: the ToRadio / FromRadio protobufs and
// the messages inside them, hand-written (same style as meshproto.h). Written
// from the Meshtastic 2.7 sources (src/mesh/PhoneAPI.cpp,
// src/nimble/NimbleBluetooth.cpp, protobufs/, the generated nanopb headers).
// No hardware: it also builds on the host (tools/hostsim/phontest.cpp).

#include <stddef.h>
#include <stdint.h>

namespace ph {

// FromRadio oneof field numbers (mesh.proto)
constexpr uint32_t FROM_PACKET = 2;
constexpr uint32_t FROM_MY_INFO = 3;
constexpr uint32_t FROM_NODE_INFO = 4;
constexpr uint32_t FROM_CONFIG = 5;
constexpr uint32_t FROM_CONFIG_COMPLETE = 7;
constexpr uint32_t FROM_MODULE_CONFIG = 9;
constexpr uint32_t FROM_CHANNEL = 10;
constexpr uint32_t FROM_QUEUE_STATUS = 11;
constexpr uint32_t FROM_METADATA = 13;
constexpr uint32_t FROM_DEVICE_UI = 17;

// Config / ModuleConfig oneof field numbers (config.proto / module_config.proto):
// the oneof payload is itself the field - there is no id field. The app's
// get_config / get_module_config requests use the 0-based enum (DEVICE = 0 ...),
// so the field number is the request value + 1.
constexpr uint32_t CFG_DEVICE = 1, CFG_POSITION = 2, CFG_POWER = 3, CFG_NETWORK = 4,
    CFG_DISPLAY = 5, CFG_LORA = 6, CFG_BLUETOOTH = 7, CFG_SECURITY = 8, CFG_SESSIONKEY = 9,
    CFG_DEVICE_UI = 10;
constexpr uint32_t MOD_MQTT = 1, MOD_SERIAL = 2, MOD_EXTNOTIF = 3, MOD_STOREFWD = 4,
    MOD_RANGETEST = 5, MOD_TELEMETRY = 6, MOD_CANNED = 7, MOD_AUDIO = 8, MOD_REMOTEHW = 9,
    MOD_NEIGHBORINFO = 10, MOD_AMBIENTLIGHT = 11, MOD_DETECTIONSENSOR = 12, MOD_PAXCOUNTER = 13,
    MOD_STATUSMESSAGE = 14, MOD_TRAFFIC = 15, MOD_TAK = 16;

struct MyInfo {
  uint32_t nodeNum, rebootCount, minAppVersion, nodedbCount;
  const char *pioEnv;
};
size_t myInfoMsg(const MyInfo &m, uint8_t *out, size_t cap);

// The sub-messages may be pre-encoded (user: ph::userMsg or mt::userEncode,
// position: mt::positionEncode, metrics: ph::deviceMetricsMsg) or absent.
struct NodeInfoMsg {
  uint32_t num;
  const uint8_t *userSub;
  size_t userSubLen;
  const uint8_t *posSub;
  size_t posSubLen;
  float snr;
  uint32_t lastHeard;
  const uint8_t *metricsSub;
  size_t metricsSubLen;
  uint8_t channel;
  bool viaMqtt;
  int8_t hops;  // -1 = unknown
  bool favorite;
};
size_t nodeInfoMsg(const NodeInfoMsg &n, uint8_t *out, size_t cap);

// meshtastic.DeviceMetrics (the fields the app displays)
size_t deviceMetricsMsg(uint32_t batteryLevel, float voltage, float chUtil, float airUtilTx,
                        uint32_t uptime, uint8_t *out, size_t cap);

struct MetadataMsg {
  const char *firmwareVersion;  // 17 characters or fewer
  uint32_t positionFlags;
  uint32_t excludedModules;
};
size_t metadataMsg(const MetadataMsg &m, uint8_t *out, size_t cap);
// Fixed inside: state version 24, can shutdown, wifi and bluetooth, role
// client, hardware model PRIVATE (255).

struct ChannelMsg {
  int32_t index;
  const char *name;
  const uint8_t *psk;
  size_t pskLen;
  bool uplink, downlink;
  bool disabled;  // an unused slot (stock always has 8): role DISABLED
};
size_t channelMsg(const ChannelMsg &c, uint8_t *out, size_t cap);

// meshtastic.MeshPacket as the app sees it (the decoded oneof is always set)
struct PacketMsg {
  uint32_t from, to, id;
  uint8_t channel, hopLimit;
  bool wantAck, viaMqtt;
  uint32_t rxTime;
  float snr;
  uint32_t port;  // decoded Data portnum
  const uint8_t *payload;
  size_t payloadLen;
  bool wantResponse;
  uint32_t requestId;  // the admin / routing reply points at the request's id
};
size_t packetMsg(const PacketMsg &p, uint8_t *out, size_t cap);

// meshtastic.Data (a standalone encoder; the outer packetMsg inlines this)
size_t dataMsg(uint32_t port, const uint8_t *payload, size_t payloadLen, bool wantResponse,
               uint32_t requestId, uint8_t *out, size_t cap);

struct QueueStatusMsg {
  int32_t res;
  uint32_t free, maxlen, meshPacketId;
};
size_t queueStatusMsg(const QueueStatusMsg &q, uint8_t *out, size_t cap);

// Config sub-messages (each a complete sub-protobuf)
// tzdef: POSIX TZ string ("" = none). Never "managed": that makes the app lock
// its settings screens.
size_t deviceConfigMsg(uint32_t nodeInfoSecs, const char *tzdef, uint8_t *out, size_t cap, uint32_t role = 0);
size_t positionConfigMsg(uint32_t broadcastSecs, bool gpsEnabled, bool fixedPosition, uint32_t flags, uint8_t *out,
                         size_t cap);
size_t powerConfigMsg(uint32_t shutdownAfterSecs, uint32_t lsSecs, uint8_t *out, size_t cap);
size_t networkConfigMsg(bool wifiEnabled, const char *ntpServer, uint8_t *out, size_t cap);
size_t displayConfigMsg(uint32_t screenOnSecs, bool flip, bool wakeOnMotion, bool longName,
                        uint8_t *out, size_t cap);
size_t loraConfigMsg(bool usePreset, uint32_t preset, uint32_t region, uint32_t channelNum,
                     uint32_t hopLimit, bool txEnabled, int32_t txPower, bool okToMqtt,
                     uint8_t *out, size_t cap);
size_t bluetoothConfigMsg(bool enabled, uint32_t mode, uint8_t *out, size_t cap);
size_t telemetryModuleConfigMsg(uint32_t deviceIntervalSecs, bool deviceEnabled, uint8_t *out,
                                size_t cap);

// Wrappers: one FromRadio message = id (0) + one of these
size_t wrap(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap);
size_t wrapScalar(uint32_t tag, uint32_t value, uint8_t *out, size_t cap);  // config_complete_id
size_t configMsg(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap);
size_t moduleConfigMsg(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap);

// ---- ToRadio: the app writes these to us, one complete protobuf per BLE write ----
struct ToRadioPacket {
  uint32_t from, to, id;  // from is 0 (the app is the local node)
  uint8_t channel, hopLimit;
  bool wantAck;
  uint32_t port;  // decoded Data
  const uint8_t *payload;  // points into the caller's buffer
  size_t payloadLen;
  bool wantResponse;
};
struct ToRadio {
  int kind;  // 0 none, 1 packet, 2 want_config, 3 disconnect, 4 heartbeat
  uint32_t nonce;  // want_config_id / heartbeat nonce
  ToRadioPacket packet;
};
// Lenient: unknown fields are skipped. False only on a malformed buffer.
bool toRadioDecode(const uint8_t *buf, size_t len, ToRadio &out);

// ---- AdminMessage (the payload of a Data with portnum 6) ----
enum AdminKind {
  ADM_GET_CHANNEL = 1, ADM_GET_OWNER = 2, ADM_GET_CONFIG = 3, ADM_GET_MODULE_CONFIG = 4,
  ADM_GET_DEVICE_METADATA = 5, ADM_SET_OWNER = 6, ADM_SET_CHANNEL = 7,
  ADM_SET_CONFIG = 8,   // config = the Config oneof tag; lora holds a LoRa config
  ADM_OTHER = 9,        // well-formed, no special decoding: see `field`
};
// The LoRa section of a set_config (Config.lora), only what we can apply.
struct LoraSet {
  bool usePreset;
  uint32_t preset, region, hopLimit, channelNum;  // Meshtastic enum codes / values
};
struct AdminReq {
  int kind;
  uint32_t field;  // the AdminMessage oneof field number (any kind)
  uint32_t value;  // channel index / config type / module type / set_time_only / reboot s
  char longName[40], shortName[5];  // set_owner
  char channelName[12];
  const uint8_t *psk;  // set_channel (into the caller's buffer)
  size_t pskLen;
  uint32_t config;  // set_config: which Config section (1 = device, 6 = lora)
  LoraSet lora;
  char tzdef[48];   // set_config(device).tzdef, "" if absent
  // set_config(position): fixed_position, gps_mode (-1 = absent)
  int fixedPosition, gpsMode;
  // ADM_OTHER with a length-delimited value (e.g. set_fixed_position's
  // Position), pointing into the request
  const uint8_t *sub;
  size_t subLen;
};
bool adminDecode(const uint8_t *buf, size_t len, AdminReq &out);
// Response payloads (raw AdminMessage bytes; send them as a Data with
// portnum 6 and request_id = the request's packet id):
size_t adminGetChannelResponse(const ChannelMsg &c, uint8_t *out, size_t cap);
size_t adminGetOwnerResponse(const char *id, const char *longName, const char *shortName,
                             uint8_t *out, size_t cap);
size_t adminGetConfigResponse(uint32_t tag, const uint8_t *sub, size_t subLen, uint8_t *out,
                              size_t cap);
size_t adminGetModuleConfigResponse(uint32_t tag, const uint8_t *sub, size_t subLen,
                                    uint8_t *out, size_t cap);
size_t adminGetDeviceMetadataResponse(const MetadataMsg &m, uint8_t *out, size_t cap);
// Any other response: AdminMessage { field: sub } (present even when empty, as
// a oneof member must be). Strings are encoded the same way.
size_t adminResponse(uint32_t field, const uint8_t *sub, size_t subLen, uint8_t *out, size_t cap);
// meshtastic.User
size_t userMsg(const char *id, const char *longName, const char *shortName, uint32_t hwModel,
               uint8_t *out, size_t cap);

}  // namespace ph
