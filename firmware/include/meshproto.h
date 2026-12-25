#pragma once

// Meshtastic's over-the-air format, as of firmware 2.7: the 16-byte packet
// header, AES-CTR channel encryption, the handful of protobuf messages the
// mesh uses, and the radio parameters per region and modem preset. Written
// from the Meshtastic sources (firmware/meshtastic/src/mesh/*, protobufs/) so
// this board can talk to stock Meshtastic nodes. No hardware here: it also
// builds on the host (tools/hostsim/meshtest.cpp).

#include <stddef.h>
#include <stdint.h>

namespace mt {

constexpr uint32_t BROADCAST = 0xFFFFFFFF;
constexpr size_t HEADER_LEN = 16;
constexpr size_t MAX_PACKET = 255;           // SX126x FIFO
constexpr size_t MAX_ENCRYPTED = MAX_PACKET - HEADER_LEN;
constexpr size_t TEXT_MAX = 200;             // what the phone apps allow
constexpr uint8_t HOP_LIMIT = 3;             // Meshtastic's default (HOP_RELIABLE)
constexpr uint8_t SYNC_WORD = 0x2B;
constexpr uint16_t PREAMBLE = 16;
constexpr uint8_t HW_PRIVATE = 255;          // HardwareModel PRIVATE_HW

enum Port : uint32_t {
  PORT_TEXT = 1,
  PORT_POSITION = 3,
  PORT_NODEINFO = 4,
  PORT_ROUTING = 5,
  PORT_ADMIN = 6,
  PORT_TELEMETRY = 67,
  PORT_TRACEROUTE = 70,
};

// Packet header, little-endian on air. flags = hop_limit (bits 0-2) | want_ack
// (3) | via_mqtt (4) | hop_start (5-7). next_hop / relay_node are the last byte
// of a node number, 0 = none.
struct Header {
  uint32_t to, from, id;
  uint8_t hopLimit, hopStart;
  bool wantAck, viaMqtt;
  uint8_t channel;  // channel hash
  uint8_t nextHop, relayNode;
};
void headerWrite(const Header &h, uint8_t *out);
void headerRead(const uint8_t *in, Header &h);

// Regions: Meshtastic's table, minus the 2.4 GHz one the SX1262 can't do.
// Index 0 is "not chosen": the radio stays off until you pick one.
struct Region {
  const char *name;
  uint8_t code;        // Config.LoRaConfig.RegionCode
  float start, end;    // MHz
  uint8_t dutyCycle;   // percent of each hour we may transmit
  uint8_t powerLimit;  // dBm
};
extern const Region REGIONS[];
extern const int REGION_COUNT;

struct Preset {
  const char *name;    // also the default channel's name, which picks the frequency slot
  uint8_t code;        // Config.LoRaConfig.ModemPreset
  float bwKHz;
  uint8_t sf, cr;
};
extern const Preset PRESETS[];  // index 0 = LongFast, Meshtastic's default
extern const int PRESET_COUNT;

struct Key {
  uint8_t bytes[32];
  uint8_t len;  // 0 = no encryption, 16 = AES-128, 32 = AES-256
};
// A channel PSK as configured: 0 bytes / {0} = none, {n} = default key #n,
// 16 or 32 bytes as is (shorter ones are zero-padded to 16).
bool keyFromPsk(const uint8_t *psk, size_t len, Key &out);
uint8_t channelHash(const char *name, const Key &key);
uint32_t djb2(const char *s);
int regionByCode(uint32_t code);  // index into REGIONS, -1 if we don't have it
int presetByCode(uint32_t code);  // index into PRESETS, -1 if we don't have it
// Centre frequency: slot 1..slotCount() (lora.channel_num, a "frequency slot"),
// or 0 to let the primary channel's name hash to one. Falls back to
// LongFast's width when the preset is wider than the band.
float channelFrequency(const Region &r, const Preset &p, const char *channelName, uint32_t slot = 0);
uint32_t slotCount(const Region &r, const Preset &p);
const Preset &usablePreset(const Region &r, const Preset &p);
// Time to notice another transmission starting (CAD + turnaround), the unit of
// the random back-off windows.
uint32_t slotTimeMs(const Preset &p);

// AES-CTR in place; encrypting and decrypting are the same. The nonce is
// packet id (8 bytes LE) + sender (4 bytes LE) + a 4-byte block counter.
void crypt(const Key &key, uint32_t from, uint32_t id, uint8_t *buf, size_t len);

// ---- protobuf messages (only the fields we use) ----

// meshtastic.Data, the decrypted payload of every packet
struct Data {
  uint32_t port;
  const uint8_t *payload;
  size_t payloadLen;
  bool wantResponse;
  uint32_t requestId, replyId, emoji;
  bool hasBitfield;
  uint32_t bitfield;  // bit 0 ok_to_mqtt, bit 1 want_response
};
bool dataDecode(const uint8_t *buf, size_t len, Data &d);
size_t dataEncode(const Data &d, uint8_t *out, size_t cap);

// meshtastic.User (NODEINFO_APP)
struct User {
  char id[12];         // "!1234abcd"
  char longName[40];
  char shortName[5];   // up to 4 characters (UTF-8 bytes beyond that are dropped)
  uint32_t hwModel;
  uint32_t role;
  bool hasPublicKey;
};
bool userDecode(const uint8_t *buf, size_t len, User &u);
size_t userEncode(const User &u, const uint8_t mac[6], uint8_t *out, size_t cap);

// meshtastic.Position (POSITION_APP). lat / lon in 1e-7 degrees.
struct Position {
  bool hasLatLon;
  int32_t lat, lon;
  bool hasAlt;
  int32_t alt;        // m
  uint32_t time;      // unix
  uint32_t precision; // bits kept, 32 = exact
  uint32_t source;    // location_source: 0 unset, 1 manual, 2 internal GPS, 3 external
};
bool positionDecode(const uint8_t *buf, size_t len, Position &p);
size_t positionEncode(const Position &p, uint8_t *out, size_t cap);
// Keep the top `bits` bits and move to the middle of that cell, as Meshtastic does.
int32_t truncateCoord(int32_t v, uint32_t bits);

// meshtastic.Telemetry (TELEMETRY_APP): device and environment metrics
struct Telemetry {
  uint32_t time;
  bool hasDevice;
  bool hasBattery;
  uint32_t battery;   // %, 101 = on external power
  bool hasVoltage;
  float voltage;
  float chUtil, airUtilTx;
  uint32_t uptime;
  bool hasEnv;
  float temperature, humidity, pressure;
};
bool telemetryDecode(const uint8_t *buf, size_t len, Telemetry &t);
size_t telemetryEncode(const Telemetry &t, uint8_t *out, size_t cap);

// meshtastic.Routing: an ACK is error_reason NONE, sent with request_id set
size_t routingAckEncode(uint8_t *out, size_t cap);
bool routingDecode(const uint8_t *buf, size_t len, uint32_t &errorReason);

// Base64, standard or URL alphabet, padding optional. Decode returns the byte
// count, or -1 if it isn't base64 or doesn't fit.
int base64Decode(const char *in, uint8_t *out, size_t cap);
size_t base64Encode(const uint8_t *in, size_t len, char *out, size_t cap);

// A channel set as the phone apps share it: "https://meshtastic.org/e/#..." (a
// ChannelSet protobuf in base64url). Channel 0 is the primary.
constexpr int MAX_CHANNELS = 8;
struct ChannelSettings {
  char name[12];       // "" on the primary = the preset's name
  uint8_t psk[32];
  uint8_t pskLen;
  uint8_t precision;   // position precision bits, 0 = not set
};
struct ChannelSet {
  ChannelSettings channels[MAX_CHANNELS];
  int count;
  bool hasLora;        // the link also carries LoRa settings:
  uint32_t region, preset, hopLimit, slot;  // Meshtastic enum codes; slot = channel_num
  bool okToMqtt;
};
bool channelSetFromUrl(const char *url, ChannelSet &out);

}  // namespace mt
