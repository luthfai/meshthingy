// Checks the Meshtastic wire format in src/mesh/proto.cpp against values known
// from stock Meshtastic: the default channel's hash, the LongFast frequencies,
// and an encrypted text packet (cross-checked with openssl by build.sh).
#include <cmath>
#include <cstdio>
#include <cstring>
#include "meshproto.h"
#include "owner.example.h"

static int failures = 0;

#define CHECK(cond, ...)                \
  do {                                  \
    if (cond) {                         \
      printf("ok    ");                 \
    } else {                            \
      printf("FAIL  ");                 \
      failures++;                       \
    }                                   \
    printf(__VA_ARGS__);                \
    printf("\n");                       \
  } while (0)

static void hex(const char *label, const uint8_t *b, size_t n) {
  printf("%s", label);
  for (size_t i = 0; i < n; i++) printf("%02x", b[i]);
  printf("\n");
}

int main() {
  using namespace mt;
  const uint8_t psk1 = 1;
  Key key;
  keyFromPsk(&psk1, 1, key);
  CHECK(key.len == 16 && key.bytes[0] == 0xd4 && key.bytes[15] == 0x01, "default key AQ== expands");
  CHECK(channelHash("LongFast", key) == 8, "LongFast default channel hash is 8 (got %u)", channelHash("LongFast", key));

  const Region *us = nullptr, *eu = nullptr, *tw = nullptr;
  for (int i = 0; i < REGION_COUNT; i++) {
    if (!strcmp(REGIONS[i].name, "US")) us = &REGIONS[i];
    if (!strcmp(REGIONS[i].name, "EU_868")) eu = &REGIONS[i];
    if (!strcmp(REGIONS[i].name, "TW")) tw = &REGIONS[i];
  }
  float fTw = channelFrequency(*tw, PRESETS[0], "LongFast");
  CHECK(fabsf(fTw - 923.875f) < 0.001f, "TW LongFast at 923.875 MHz, slot 16 of 20 (got %.3f)", fTw);
  float fUs = channelFrequency(*us, PRESETS[0], "LongFast");
  float fEu = channelFrequency(*eu, PRESETS[0], "LongFast");
  CHECK(fabsf(fUs - 906.875f) < 0.001f, "US LongFast at 906.875 MHz (got %.3f)", fUs);
  CHECK(fabsf(fEu - 869.525f) < 0.001f, "EU_868 LongFast at 869.525 MHz (got %.3f)", fEu);
  CHECK(djb2("LongFast") % 104 == 19, "US LongFast slot 20 of 104 (got %u)", djb2("LongFast") % 104 + 1);
  const Preset &turbo = usablePreset(*eu, PRESETS[8]);
  CHECK(!strcmp(turbo.name, "LongFast"), "ShortTurbo is too wide for EU_868, falls back to LongFast");
  CHECK(slotTimeMs(PRESETS[0]) == 28, "LongFast slot time 28 ms (got %u)", slotTimeMs(PRESETS[0]));

  Header h = {BROADCAST, 0x12345678, 0xCAFEF00D, 3, 3, false, false, 8, 0, 0x78};
  uint8_t hb[16];
  headerWrite(h, hb);
  const uint8_t wantHeader[16] = {0xff, 0xff, 0xff, 0xff, 0x78, 0x56, 0x34, 0x12,
                                  0x0d, 0xf0, 0xfe, 0xca, 0x63, 0x08, 0x00, 0x78};
  CHECK(!memcmp(hb, wantHeader, 16), "header bytes (flags 0x63 = hop_limit 3, hop_start 3)");
  Header back;
  headerRead(hb, back);
  CHECK(back.to == h.to && back.from == h.from && back.id == h.id && back.hopLimit == 3 && back.hopStart == 3 &&
            back.channel == 8 && back.relayNode == 0x78 && !back.wantAck,
        "header round trip");

  // A text message as the phone apps send it: portnum 1, payload, bitfield 0
  const char *text = "hello mesh";
  Data d = {};
  d.port = PORT_TEXT;
  d.payload = (const uint8_t *)text;
  d.payloadLen = strlen(text);
  d.hasBitfield = true;
  uint8_t plain[64];
  size_t n = dataEncode(d, plain, sizeof plain);
  const uint8_t wantData[] = {0x08, 0x01, 0x12, 0x0a, 'h', 'e', 'l', 'l', 'o', ' ', 'm', 'e', 's', 'h', 0x48, 0x00};
  CHECK(n == sizeof wantData && !memcmp(plain, wantData, n), "Data encoding");
  Data dd;
  CHECK(dataDecode(plain, n, dd) && dd.port == 1 && dd.payloadLen == 10 && !memcmp(dd.payload, text, 10),
        "Data round trip");

  uint8_t enc[64];
  memcpy(enc, plain, n);
  crypt(key, h.from, h.id, enc, n);
  hex("key    ", key.bytes, 16);
  uint8_t iv[16] = {0x0d, 0xf0, 0xfe, 0xca, 0, 0, 0, 0, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0};
  hex("iv     ", iv, 16);
  hex("plain  ", plain, n);
  hex("cipher ", enc, n);
  uint8_t dec[64];
  memcpy(dec, enc, n);
  crypt(key, h.from, h.id, dec, n);
  CHECK(!memcmp(dec, plain, n), "decrypt(encrypt(x)) == x");
  Data wrong;
  CHECK(!dataDecode(enc, n, wrong) || wrong.port != 1, "ciphertext doesn't parse as the same Data");

  // Long payload: crosses several AES blocks
  uint8_t big[200], big2[200];
  for (int i = 0; i < 200; i++) big[i] = i;
  memcpy(big2, big, 200);
  crypt(key, 1, 2, big2, 200);
  crypt(key, 1, 2, big2, 200);
  CHECK(!memcmp(big, big2, 200), "200-byte round trip");

  User u = {};
  strcpy(u.id, "!12345678");
  strcpy(u.longName, "meshthingy 5678");
  strcpy(u.shortName, "5678");
  u.hwModel = HW_PRIVATE;
  const uint8_t mac[6] = {1, 2, 0x12, 0x34, 0x56, 0x78};
  uint8_t ub[96];
  size_t un = userEncode(u, mac, ub, sizeof ub);
  User ub2;
  CHECK(un && userDecode(ub, un, ub2) && !strcmp(ub2.longName, u.longName) && !strcmp(ub2.shortName, "5678") &&
            ub2.hwModel == 255,
        "User round trip (%zu bytes)", un);

  Position p = {true, -62005100, 1068451300, true, -12, 1761900000, 32};
  uint8_t pb[64];
  size_t pn = positionEncode(p, pb, sizeof pb);
  Position p2;
  CHECK(pn && positionDecode(pb, pn, p2) && p2.lat == p.lat && p2.lon == p.lon && p2.alt == -12 &&
            p2.time == p.time && p2.precision == 32,
        "Position round trip, negative altitude (%zu bytes)", pn);
  CHECK(truncateCoord(1068451300, 13) == (int32_t)((1068451300u & 0xFFF80000u) + (1u << 18)), "position precision 13");

  Telemetry t = {};
  t.hasDevice = t.hasBattery = t.hasVoltage = true;
  t.battery = 64;
  t.voltage = 3.92f;
  t.uptime = 3600;
  uint8_t tb[64];
  size_t tn = telemetryEncode(t, tb, sizeof tb);
  Telemetry t2;
  CHECK(tn && telemetryDecode(tb, tn, t2) && t2.hasDevice && t2.battery == 64 && fabsf(t2.voltage - 3.92f) < 1e-4f &&
            t2.uptime == 3600,
        "Telemetry round trip");

  // The Taiwan community's channel set (owner.example.h)
  ChannelSet cs;
  CHECK(channelSetFromUrl(OWNER_CHANNEL_URL, cs) && cs.count == 4, "Taiwan channel link decodes, %d channels", cs.count);
  CHECK(!cs.channels[0].name[0] && cs.channels[0].pskLen == 1 && cs.channels[0].psk[0] == 1 && cs.channels[0].precision == 15,
        "  primary: preset name, key AQ==, precision 15");
  CHECK(!strcmp(cs.channels[1].name, "MeshTW") && !strcmp(cs.channels[2].name, "SignalTest") &&
            !strcmp(cs.channels[3].name, "Emergency!") && cs.channels[1].pskLen == 32 && cs.channels[3].precision == 32,
        "  MeshTW, SignalTest, Emergency! with 32-byte keys");
  int twIndex = regionByCode(cs.region), mfIndex = presetByCode(cs.preset);
  CHECK(cs.hasLora && twIndex >= 0 && !strcmp(REGIONS[twIndex].name, "TW") && mfIndex >= 0 &&
            !strcmp(PRESETS[mfIndex].name, "MediumFast") && cs.slot == 1 && cs.hopLimit == 3 && cs.okToMqtt,
        "  LoRa: TW, MediumFast, slot 1, hop limit 3, ok to MQTT");
  float fMf = channelFrequency(REGIONS[twIndex], PRESETS[mfIndex], "MediumFast", 1);
  CHECK(fabsf(fMf - 920.125f) < 0.001f, "TW MediumFast slot 1 at 920.125 MHz (got %.3f)", fMf);
  float fAuto = channelFrequency(REGIONS[twIndex], PRESETS[mfIndex], "MediumFast", 0);
  CHECK(fabsf(fAuto - 922.125f) < 0.001f, "  (slot from the name would be 922.125 MHz: got %.3f)", fAuto);
  Key mf, meshTw;
  keyFromPsk(cs.channels[0].psk, cs.channels[0].pskLen, mf);
  keyFromPsk(cs.channels[1].psk, cs.channels[1].pskLen, meshTw);
  printf("      hashes: MediumFast %u, MeshTW %u, SignalTest %u, Emergency! %u\n", channelHash("MediumFast", mf),
         channelHash("MeshTW", meshTw), [&] { Key k; keyFromPsk(cs.channels[2].psk, 32, k); return channelHash("SignalTest", k); }(),
         [&] { Key k; keyFromPsk(cs.channels[3].psk, 32, k); return channelHash("Emergency!", k); }());
  char b64[64];
  base64Encode(cs.channels[1].psk, 32, b64, sizeof b64);
  CHECK(!strcmp(b64, "isDhHrNpJPlGX3GBJBX6kjuK7KQNp4Z0M7OTDpnX5N4="), "base64 round trip of the MeshTW key");
  uint8_t one[4];
  CHECK(base64Decode("AQ==", one, sizeof one) == 1 && one[0] == 1 && base64Decode("not base64!", one, 4) == -1,
        "base64: AQ== is {1}, junk is rejected");

  uint8_t ack[8];
  size_t an = routingAckEncode(ack, sizeof ack);
  uint32_t reason = 99;
  CHECK(an == 2 && ack[0] == 0x18 && ack[1] == 0 && routingDecode(ack, an, reason) && reason == 0, "Routing ACK");

  printf("%s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
  return failures ? 1 : 0;
}
