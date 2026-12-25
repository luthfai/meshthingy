#pragma once

// Meshtastic-compatible LoRa mesh node (src/mesh/). It talks to stock
// Meshtastic devices on a channel set like the phone apps share
// ("https://meshtastic.org/e/#..."): the primary channel sets the frequency
// and carries our broadcasts; secondary channels carry their own messages. Until one
// is imported it's the preset's public channel. Supported: text messages
// to everyone or to one node, node info, positions (if Settings > Share GPS),
// device telemetry, ACKs, and relaying other nodes' packets like a stock
// CLIENT. Not implemented:
// PKI-encrypted direct messages (nodes fall back to channel encryption for
// us, since we announce no public key).
//
// The phone-app protocol (src/phone/) speaks the stock Meshtastic BLE API:
// the stock app reads the config handshake, messages, nodes, channels and
// delivery status, and sends admin and text packets through phoneService().

// Nodes and messages persist in LittleFS. The radio runs while Settings > Mesh
// radio is on and a LoRa region is chosen; meshService() is called from
// powerService() and from the sleep loop, which DIO1 wakes for each packet.

#include <stddef.h>
#include <stdint.h>

#include "meshproto.h"

static const uint32_t MESH_BROADCAST = 0xFFFFFFFF;

// Nodes remembered. The station hears more than 80 within half an hour; a node
// pushed out of the list loses its name, and asking for it again costs airtime.
#if defined(STATION) && STATION
static const int MESH_NODE_CAP = 300;
#else
static const int MESH_NODE_CAP = 80;
#endif

struct MeshNode {
  uint32_t num;
  char shortName[5];
  char longName[40];
  bool hasUser;
  uint32_t heardTime;  // unix time of the last packet, 0 if the clock wasn't set
  uint32_t heardMs;    // millis() of the last packet this session, 0 = none
  float snr;
  int16_t rssi;
  int8_t hops;         // hops away, -1 unknown
  bool viaMqtt;
  uint8_t channel;     // the channel we last heard it on: our direct messages use it
  bool hasPos;
  int32_t lat, lon;    // 1e-7 degrees
  int32_t alt;
  uint8_t battery;     // %, 0 unknown, 101 powered
  float voltage;
};

// Kept beside it for this session, not saved (MeshNode is the file's layout)
struct MeshNodeExtra {
  uint32_t packets;  // its packets heard, repeats not counted
  uint8_t role;      // Meshtastic's Role code, from its node info; 0 = client or not heard yet
  uint8_t via;       // low byte of the node that relayed its last packet to us, 0 = direct / unknown
};

enum class MsgStatus : uint8_t { Received, Queued, Sent, Relayed, Delivered, Failed };

struct MeshMessage {
  uint32_t from, to, id;
  uint32_t time;   // unix, 0 if unknown
  uint32_t atMs;   // millis() this session, 0 if loaded from flash
  float snr;
  int8_t hops;
  MsgStatus status;
  bool unread;
  uint8_t channel; // index into the channel set
  char text[201];  // UTF-8 as received
};

struct MeshStats {
  uint32_t rx, rxBad, rxDupe, rxOther;  // other = not our channel / not decodable
  // Proof that other nodes hear our transmissions: our own packets heard
  // rebroadcast (echoes), and packets addressed to us (ACKs, replies, DMs).
  uint32_t echoes, toUs;
  uint32_t tx, relayed;
  float airUtilTx;  // % of the last hour spent transmitting
  float chUtil;     // % of the last hour the channel carried packets we heard
};

void meshBegin();          // after settingsLoad(); mounts storage, starts the radio
void meshApplySettings();  // after Settings changes: mesh radio, region, preset
void meshService();
uint32_t meshDueInMs();    // until the mesh needs the CPU again, for the sleep timer
bool meshActive();         // radio receiving: DIO1 can wake the chip
void meshSave();           // write nodes and messages now (before power off)

uint32_t meshNodeNum();
const char *meshLongName();
const char *meshShortName();
void meshSetNames(const char *longName, const char *shortName);  // announces them
void meshAnnounce();  // re-broadcast our node info to everyone (the app's heartbeat ping)

// Beacon mode (src/beacon.cpp) sends its own broadcasts from a screenless
// boot: it holds off the periodic ones, then queues these.
void meshHoldBroadcasts();
// Per Settings > Share GPS (false if Off). fresh = a fix from this boot; an
// older one goes out without a time.
bool meshSendPosition(double lat, double lng, float altM, bool fresh);
void meshSendTelemetry();
// Where we are, for position broadcasts, the phone app and distances: the
// fixed position (Settings > Position: Fixed, once set) or a GPS fix under
// 30 min old. manual = it's the fixed one. False if neither.
bool meshOwnPosition(double &lat, double &lng, float &altM, bool *manual = nullptr);
void meshPositionChanged();  // the fixed position changed: broadcast it in a few seconds
bool meshTxPending();  // something queued or on the air (not counting DMs waiting for an ACK)
// The primary channel's name and key (base64); "" = preset name / default key.
bool meshChannel(char *name, size_t nameLen, char *pskB64, size_t pskLen);
bool meshSetChannel(const char *name, const char *pskB64);
// Replaces all channels, and region / preset / slot / hop limit if the link has them.
bool meshImportChannelUrl(const char *url);
int meshChannelCount();
const char *meshChannelName(int i);  // the primary's is the preset's when unnamed

// to: MESH_BROADCAST (everyone on `channel`) or a node number (on the channel we
// hear it on). False if the mesh is off or the queue is full.
bool meshSendText(const char *text, uint32_t to, int channel = 0);

// Raw Data send (the phone-app layer, src/phone/, uses this). The caller picks
// the packet id (0 = choose one) and the channel; TEXT sends are recorded as
// messages, other ports are not. False if the mesh is off or the queue is full.
// wantAck: also for a broadcast (the app sets it on channel messages, as
// stock): retried until a rebroadcast is heard, else reported Failed.
bool meshSendData(uint32_t to, int channel, uint32_t id, uint32_t port, const uint8_t *payload,
                  size_t len, bool wantResponse, uint32_t *idOut = nullptr, bool wantAck = false);

// Channel set access for the phone-app layer (name, key, precision per index).
const mt::ChannelSettings *meshChannelSettingsAt(int i);
// Replace channel i's name and key (the phone app's set_channel); the radio
// restarts. pskLen 0 = unencrypted, 16/32 = the key's raw bytes.
bool meshSetChannelAt(int i, const char *name, const uint8_t *psk, uint8_t pskLen);

// TX queue occupancy for the app's queueStatus: free / max slots, oldest id.
void meshQueueStatus(uint8_t *free, uint8_t *maxlen, uint32_t *oldestId);
// The channel set says our packets may be gated to MQTT.
bool meshOkToMqtt();

int meshNodeCount();
const MeshNode &meshNodeAt(int i);  // most recently heard first
const MeshNodeExtra &meshNodeExtraAt(int i);
uint32_t meshRoleCode();            // our role as Meshtastic's Config.DeviceConfig.Role
const MeshNode *meshFindNode(uint32_t num);
const MeshNode *meshFindNodeByName(const char *shortOrId);  // "ABCD" or "!1234abcd"
// Short name, or "!" + the last 4 hex digits; "You" for us, "All" for broadcast.
const char *meshNodeName(uint32_t num, char *buf, size_t len);

int meshMessageCount();
const MeshMessage &meshMessageAt(int i);  // newest first
int meshUnread();
void meshMarkRead(int i);
void meshMarkAllRead();

// A message that should alert (per Settings > Mesh alerts).
bool meshTakeAlert(MeshMessage &out);
// Called for every new text message (Bluetooth forwards them to the phone;
// the phone-app layer queues them as FromRadio packets). Up to three hooks.
void meshOnMessage(void (*hook)(const MeshMessage &m));
// Called when one of our packets' delivery status changes (id = its packet id).
void meshOnStatus(void (*hook)(uint32_t id, MsgStatus s));
// Called for each text message we send from this board (the Mesh app, the
// Bluetooth console, the web page) - not for the phone app's own sends. The
// phone-app layer copies them to the app, as stock does (ccToPhone).
void meshOnSent(void (*hook)(const MeshMessage &m));

// A routing response heard over the air (a peer's ACK/NAK for a packet we
// sent), as received from the radio - before any status update.
void meshOnRouting(void (*hook)(const mt::Header &, const mt::Data &, float snr,
                                uint8_t channel));

const MeshStats &meshStats();
const char *meshStatus();   // "Off", "Choose a region", "Radio error", "Listening", ...
float meshFrequency();      // MHz
const char *meshPresetName();
const char *meshRegionName();
int8_t meshTxPower();       // dBm
