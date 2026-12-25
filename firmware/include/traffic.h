#pragma once

// What the stationary node does as a repeater, for its web page
// (src/station_page.h): the last packets and what became of each, the
// neighbours it hears them from, packet types, and a 7-day log in 10-minute
// buckets (kept in LittleFS /traffic.bin). mesh.cpp reports the events. Only in
// the station build; in the handheld build these calls compile to nothing.

#include <stddef.h>
#include <stdint.h>
#include "meshproto.h"
#include "settings.h"  // STATION

// What became of a packet we heard for the first time
enum class Fate : uint8_t {
  Pending,    // queued, waiting for its turn on the air
  Relayed,    // we repeated it
  Covered,    // someone else repeated it first, so we didn't need to
  LastHop,    // no hops left
  ForUs,      // addressed to this node
  Elsewhere,  // its next hop is another node
  Dropped,    // queue full, duty-cycle limit or radio error
};

constexpr uint32_t TRAFFIC_ENCRYPTED = 0xFFFF;  // port of a packet we have no key for

struct PacketLog {
  uint32_t atMs;
  uint32_t from, to, id;
  uint16_t port;      // mt::Port, or TRAFFIC_ENCRYPTED
  int8_t channel;     // index into the channel set, -1 = not ours
  int8_t hops;        // taken so far, -1 unknown
  uint8_t hopLimit;   // left when we heard it
  uint8_t relayNode;  // low byte of the node we heard it from, 0 unknown
  uint8_t len;
  uint8_t copies;     // times heard, this one included
  bool viaMqtt;
  int16_t rssi;
  float snr;
  Fate fate;
};

// A node whose transmissions reach us directly. The header only carries the
// low byte of its number; num is known once we've heard its own packet.
struct Neighbour {
  uint8_t low;
  uint32_t num;        // 0 = only the low byte is known
  uint32_t heard;      // packets received from it (its own and relayed)
  uint32_t echoes;     // our own packets it repeated: proof that it hears us
  float snr, rssi;     // running averages
  uint32_t lastMs;
};

// 10 minutes. The file's magic and item size guard against layout changes.
struct TrafficBucket {
  uint32_t slot;       // unix time / 600, 0 = clock not known yet
  uint16_t secs;       // time covered
  uint16_t rx;         // all receptions
  uint16_t dupes;      // ...of a packet we already had
  uint16_t echoes;     // ...of our own packets
  uint16_t bad;        // CRC errors
  uint16_t relayed, covered, dropped;
  uint16_t own;        // our own packets sent
  uint16_t busy, air;  // 0.01 %: channel in use (ours included), our transmissions
  int16_t floor;       // quietest level the receiver saw, dBm, 0 = unknown
};

constexpr uint32_t TRAFFIC_BUCKET_S = 600;
constexpr int TRAFFIC_BUCKETS = 7 * 144;
constexpr int TRAFFIC_LOG = 60;
constexpr int TRAFFIC_NEIGHBOURS = 24;
enum TrafficType { TT_TEXT, TT_POSITION, TT_NODEINFO, TT_TELEMETRY, TT_ROUTING, TT_TRACEROUTE, TT_OTHER, TT_ENCRYPTED, TT_COUNT };

enum class Heard : uint8_t { New, Dupe, Echo };

#if STATION
void trafficBegin();    // after LittleFS is mounted
void trafficService();  // closes buckets, saves every hour
void trafficSave();     // now (before a restart)
void trafficHeard(const mt::Header &h, Heard kind, float snr, float rssi, uint32_t airMs);  // every reception
void trafficPacket(const mt::Header &h, size_t len, float snr, float rssi, uint32_t port, int channel, Fate fate);
void trafficFate(uint32_t from, uint32_t id, Fate fate);
void trafficSent(bool relay, uint32_t port, uint32_t airMs);
void trafficBad();

int trafficBucketCount();                  // stored ones, oldest first
const TrafficBucket &trafficBucketAt(int i);
TrafficBucket trafficNow();                // the running one, so far
int trafficLogCount();
const PacketLog &trafficLogAt(int i);      // 0 = newest
int trafficNeighbourCount();
const Neighbour &trafficNeighbourAt(int i);
uint32_t trafficTypeHeard(int type);       // since the restart, first receptions
uint32_t trafficTypeSent(int type);        // since the restart, our own
#else
inline void trafficBegin() {}
inline void trafficService() {}
inline void trafficSave() {}
inline void trafficHeard(const mt::Header &, Heard, float, float, uint32_t) {}
inline void trafficPacket(const mt::Header &, size_t, float, float, uint32_t, int, Fate) {}
inline void trafficFate(uint32_t, uint32_t, Fate) {}
inline void trafficSent(bool, uint32_t, uint32_t) {}
inline void trafficBad() {}
#endif
