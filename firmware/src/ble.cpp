// Bluetooth LE console and battery service (see ble.h). NimBLE runs its own
// task: received bytes are only queued there, and handled in bleService() on
// the main loop, where the mesh lives.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <stdarg.h>
#include "ble.h"
#include "mesh.h"
#include "phone.h"
#include "nimble/nimble/host/include/host/ble_gap.h"
#include "power.h"
#include "settings.h"

namespace {

const char *const NUS_SERVICE = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
const char *const NUS_RX = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";  // the phone writes here
const char *const NUS_TX = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";  // we notify here
// The Meshtastic app's service (BluetoothCommon.h in the stock firmware); the
// app speaks ToRadio / FromRadio protobufs over these.
const char *const MESH_SERVICE = "6ba1b218-15a8-461f-9fa8-5dcae273eafd";
const char *const MESH_TORADIO = "f75c76d2-129e-4dad-a1dd-7866124401e7";
const char *const MESH_FROMRADIO = "2c55e69e-4993-11ed-b878-0242ac120002";
const char *const MESH_FROMNUM = "ed9da18c-a800-4f66-a670-aa7547e34453";
constexpr uint16_t NO_CONNECTION = 0xFFFF;
constexpr uint32_t LINE_IDLE_MS = 300;  // a write without a newline counts as a line after this
constexpr uint32_t BATTERY_EVERY_MS = 60000;

bool running = false;
NimBLEServer *server = nullptr;
NimBLECharacteristic *txChar = nullptr, *batteryChar = nullptr, *fromNumChar = nullptr;
volatile uint16_t connHandle = NO_CONNECTION;
// Set in the NimBLE task, handled in bleService() (never touch the phone layer there).
volatile bool connectedFlag = false, disconnectedFlag = false;
// Link diagnostics (why an app drops straight after connecting): the security
// state when pairing / encryption finished, and how long the link lasted.
volatile bool authFlag = false;
volatile uint8_t authEncrypted = 0, authAuthenticated = 0, authBonded = 0, authKeySize = 0;
volatile uint32_t connectedAtMs = 0, linkMs = 0;
volatile uint16_t connItvl = 0;
uint32_t pin = 0;
uint32_t fromNumLast = 0;

portMUX_TYPE rxLock = portMUX_INITIALIZER_UNLOCKED;
char rxBuf[512];  // bytes from the phone, filled by the NimBLE task
size_t rxLen = 0;
uint32_t rxAt = 0;

uint32_t batteryAt = 0;

void send(const char *text) {
  if (!txChar || connHandle == NO_CONNECTION) return;
  size_t chunk = server->getPeerMTU(connHandle) - 3;
  if (chunk < 20 || chunk > 240) chunk = 20;
  size_t len = strlen(text);
  for (size_t off = 0; off < len; off += chunk) {
    txChar->setValue((const uint8_t *)text + off, min(chunk, len - off));
    txChar->notify();
    delay(5);
  }
}

void sendf(const char *fmt, ...) {
  char buf[256];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  send(buf);
}

class ServerEvents : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *, ble_gap_conn_desc *desc) override {
    connHandle = desc->conn_handle;
    // The Meshtastic app wants a long link-layer payload and a fast connection
    // interval; stock negotiates the same per connection.
    ble_gap_set_data_len(desc->conn_handle, 251, (251 + 14) * 8);
    if (server) server->updateConnParams(desc->conn_handle, 6, 12, 0, 200);
    connItvl = desc->conn_itvl;
    connectedAtMs = millis();
    connectedFlag = true;
  }
  void onAuthenticationComplete(ble_gap_conn_desc *desc) override {
    authEncrypted = desc->sec_state.encrypted;
    authAuthenticated = desc->sec_state.authenticated;
    authBonded = desc->sec_state.bonded;
    authKeySize = desc->sec_state.key_size;
    authFlag = true;
  }
  void onDisconnect(NimBLEServer *, ble_gap_conn_desc *) override {
    connHandle = NO_CONNECTION;
    linkMs = millis() - connectedAtMs;
    disconnectedFlag = true;
    // NimBLE restarts advertising itself (advertiseOnDisconnect); make sure.
    if (!NimBLEDevice::getAdvertising()->isAdvertising()) NimBLEDevice::startAdvertising();
  }
};

class RxEvents : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c) override {
    NimBLEAttValue v = c->getValue();
    portENTER_CRITICAL(&rxLock);
    size_t n = min((size_t)v.length(), sizeof rxBuf - rxLen);
    memcpy(rxBuf + rxLen, v.data(), n);
    rxLen += n;
    rxAt = millis();
    portEXIT_CRITICAL(&rxLock);
  }
};

ServerEvents serverEvents;
RxEvents rxEvents;

// The app's ToRadio writes are only queued (in the phone module); its FromRadio
// reads are served from the phone module's queue. Both are safe in the NimBLE
// task.
class MeshToRadioEvents : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c) override {
    NimBLEAttValue v = c->getValue();
    phoneToRadioData(v.data(), v.length());
  }
};
class MeshFromRadioEvents : public NimBLECharacteristicCallbacks {
  void onRead(NimBLECharacteristic *c) override {
    static uint8_t buf[512];  // the app is the only reader
    size_t n = phoneFromRadioPop(buf, sizeof buf);
    c->setValue(buf, n);
  }
};
MeshToRadioEvents meshToRadioEvents;
MeshFromRadioEvents meshFromRadioEvents;

void listNodes() {
  int n = meshNodeCount();
  if (!n) send("no nodes heard yet\n");
  for (int i = 0; i < n && i < 20; i++) {
    const MeshNode &node = meshNodeAt(i);
    char hops[8] = "?", ago[12] = "";
    if (node.hops >= 0) snprintf(hops, sizeof hops, "%d", node.hops);
    if (node.heardMs) snprintf(ago, sizeof ago, ", %lum ago", (unsigned long)((millis() - node.heardMs) / 60000));
    sendf("%-4s %-20.20s %5.1f dB, %s hops%s\n", node.hasUser ? node.shortName : "?", node.hasUser ? node.longName : "",
          node.snr, hops, ago);
  }
}

void listMessages() {
  int n = meshMessageCount();
  if (!n) send("no messages\n");
  for (int i = min(n, 10) - 1; i >= 0; i--) {
    const MeshMessage &m = meshMessageAt(i);
    char from[12], to[12];
    meshNodeName(m.from, from, sizeof from);
    meshNodeName(m.to, to, sizeof to);
    if (m.to == MESH_BROADCAST) snprintf(to, sizeof to, "#%s", meshChannelName(m.channel));
    sendf("[%s>%s] %s\n", from, to, m.text);
  }
}

void status() {
  const BatteryInfo &b = battery();
  const MeshStats &s = meshStats();
  sendf("%s (%s) !%08lx\n", meshLongName(), meshShortName(), (unsigned long)meshNodeNum());
  sendf("mesh: %s, %s %s %.3f MHz\n", meshStatus(), meshRegionName(), meshPresetName(), meshFrequency());
  sendf("rx %lu tx %lu relayed %lu, air %.1f%%\n", (unsigned long)s.rx, (unsigned long)s.tx,
        (unsigned long)s.relayed, s.airUtilTx);
  sendf("battery %d%% %.2f V\n", b.percent, b.cell);
}

void handleLine(char *s) {
  while (*s == ' ') s++;
  size_t len = strlen(s);
  while (len && (s[len - 1] == ' ' || s[len - 1] == '\r')) s[--len] = 0;
  if (!len) return;
  if (s[0] != '/') {
    send(meshSendText(s, MESH_BROADCAST) ? "> sent to all\n" : "! mesh is off or busy\n");
  } else if (!strncmp(s, "/dm ", 4)) {
    char *name = s + 4;
    char *text = strchr(name, ' ');
    if (!text) {
      send("usage: /dm NAME text\n");
      return;
    }
    *text++ = 0;
    const MeshNode *n = meshFindNodeByName(name);
    if (!n) sendf("! no node \"%s\" (see /nodes)\n", name);
    else if (meshSendText(text, n->num)) sendf("> sent to %s\n", name);
    else send("! mesh is off or busy\n");
  } else if (!strncmp(s, "/ch ", 4)) {
    char *name = s + 4;
    char *text = strchr(name, ' ');
    if (!text) {
      send("usage: /ch CHANNEL text\n");
      return;
    }
    *text++ = 0;
    int ch = -1;
    for (int i = 0; i < meshChannelCount(); i++)
      if (!strcasecmp(meshChannelName(i), name)) ch = i;
    if (ch < 0) sendf("! no channel \"%s\" (see /channels)\n", name);
    else if (meshSendText(text, MESH_BROADCAST, ch)) sendf("> sent to #%s\n", meshChannelName(ch));
    else send("! mesh is off or busy\n");
  } else if (!strcmp(s, "/channels")) {
    for (int i = 0; i < meshChannelCount(); i++) sendf("%d %s%s\n", i, meshChannelName(i), i ? "" : " (primary)");
  } else if (!strcmp(s, "/nodes")) {
    listNodes();
  } else if (!strcmp(s, "/msgs")) {
    listMessages();
  } else if (!strcmp(s, "/status")) {
    status();
  } else {
    send("text      to everyone on the primary channel\n/ch CHANNEL text\n/dm NAME text\n/channels /nodes /msgs /status\n");
  }
}

// Whole lines from what the phone sent; a partial one once it has gone quiet.
void takeLines() {
  char buf[sizeof rxBuf + 1];
  size_t n = 0;
  portENTER_CRITICAL(&rxLock);
  size_t end = rxLen;
  while (end && rxBuf[end - 1] != '\n') end--;
  if (!end && rxLen && millis() - rxAt >= LINE_IDLE_MS) end = rxLen;
  if (end) {
    memcpy(buf, rxBuf, end);
    memmove(rxBuf, rxBuf + end, rxLen - end);
    rxLen -= end;
    n = end;
  }
  portEXIT_CRITICAL(&rxLock);
  buf[n] = 0;
  for (char *line = strtok(buf, "\n"); line; line = strtok(nullptr, "\n")) handleLine(line);
}

void onMeshMessage(const MeshMessage &m) {
  if (connHandle == NO_CONNECTION) return;
  char name[12];
  meshNodeName(m.from, name, sizeof name);
  if (m.to != MESH_BROADCAST) sendf("[%s DM] %s\n", name, m.text);
  else if (m.channel) sendf("[%s #%s] %s\n", name, meshChannelName(m.channel), m.text);
  else sendf("[%s] %s\n", name, m.text);
}

void start() {
  if (running) return;
  char name[24];
  snprintf(name, sizeof name, "meshthingy %s", meshShortName());
  NimBLEDevice::init(name);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);  // as stock: +9 dBm, steadier links than the default
  // The app wants a big MTU and the longer link-layer payload; stock uses the
  // same targets (517 / 251 octets) and prefers 2M PHY on the S3.
  NimBLEDevice::setMTU(517);
  ble_gap_set_prefered_default_le_phy(BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK);
  ble_gap_write_sugg_def_data_len(251, (251 + 14) * 8);
  NimBLEDevice::setSecurityAuth(true, true, true);  // bonding, MITM (the PIN), secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
  NimBLEDevice::setSecurityPasskey(pin);
  server = NimBLEDevice::createServer();
  server->setCallbacks(&serverEvents, false);

  NimBLEService *nus = server->createService(NUS_SERVICE);
  NimBLECharacteristic *rx = nus->createCharacteristic(
      NUS_RX, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC |
                  NIMBLE_PROPERTY::WRITE_AUTHEN);
  rx->setCallbacks(&rxEvents);
  txChar = nus->createCharacteristic(
      NUS_TX, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN);
  nus->start();

  // The Meshtastic app service. Like stock's default NO_PIN mode, its
  // characteristics are open (no passkey) - the app connects and pairs with
  // nothing; the NUS console above keeps its PIN.
  NimBLEService *meshSvc = server->createService(MESH_SERVICE);
  NimBLECharacteristic *toRadio =
      meshSvc->createCharacteristic(MESH_TORADIO, NIMBLE_PROPERTY::WRITE);
  toRadio->setCallbacks(&meshToRadioEvents);
  meshSvc->createCharacteristic(MESH_FROMRADIO, NIMBLE_PROPERTY::READ)
      ->setCallbacks(&meshFromRadioEvents);
  fromNumChar = meshSvc->createCharacteristic(
      MESH_FROMNUM, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ);
  meshSvc->start();

  NimBLEService *bas = server->createService("180F");
  batteryChar = bas->createCharacteristic("2A19", NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bas->start();

  // A legacy advert is 31 bytes: flags (3) + one 128-bit UUID list (18) leave
  // no room for a second UUID (NimBLE silently drops it). The Meshtastic app
  // filters its scan by MESH_SERVICE, so that is the one advertised; NUS
  // terminals find us by name and discover the console after connecting.
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(MESH_SERVICE);
  adv->setScanResponse(true);  // the name goes in the scan response
  adv->start();
  running = true;
  batteryAt = 0;
  Serial.printf("BLE:     on as \"%s\", PIN %06lu, %d stored pairing(s)\n", name, (unsigned long)pin,
                NimBLEDevice::getNumBonds());
}

void stop() {
  if (!running) return;
  phoneReset();
  NimBLEDevice::deinit(true);
  server = nullptr;
  txChar = batteryChar = fromNumChar = nullptr;
  connHandle = NO_CONNECTION;
  fromNumLast = 0;
  running = false;
  Serial.println("BLE:     off");
}

}  // namespace

void bleBegin() {
  Preferences prefs;
  prefs.begin("ble", false);
  pin = prefs.getUInt("pin", 0);
  if (pin < 100000 || pin > 999999) {
    pin = 100000 + esp_random() % 900000;
    prefs.putUInt("pin", pin);
  }
  prefs.end();
  meshOnMessage(onMeshMessage);
  bleApplySettings();
}

void bleApplySettings() {
  if (settings.bluetooth) start();
  else stop();
}

void bleService() {
  if (!running) return;
  if (connectedFlag) {
    connectedFlag = false;
    Serial.printf("BLE:     connected (interval %.2f ms)\n", connItvl * 1.25f);
  }
  if (authFlag) {
    authFlag = false;
    Serial.printf("BLE:     security done: encrypted %u, authenticated %u, bonded %u, key %u\n", authEncrypted,
                  authAuthenticated, authBonded, authKeySize);
  }
  if (disconnectedFlag) {
    // As stock: the app's session ends with the link, so a reconnect starts
    // clean instead of reading the old session's leftover FromRadio packets.
    disconnectedFlag = false;
    phoneReset();
    Serial.printf("BLE:     disconnected after %lu ms, app session closed\n", (unsigned long)linkMs);
  }
  phoneService();
  uint32_t total = phoneFromRadioTotal();
  if (total != fromNumLast) {  // the app polls on this changing
    fromNumLast = total;
    uint8_t v[4] = {(uint8_t)total, (uint8_t)(total >> 8), (uint8_t)(total >> 16), (uint8_t)(total >> 24)};
    fromNumChar->setValue(v, sizeof v);
    if (connHandle != NO_CONNECTION) fromNumChar->notify();
  }
  takeLines();
  if (!batteryAt || millis() - batteryAt >= BATTERY_EVERY_MS) {
    batteryAt = millis();
    uint8_t pct = battery().percent;
    batteryChar->setValue(&pct, 1);
    if (connHandle != NO_CONNECTION) batteryChar->notify();
  }
}

bool bluetoothOn() { return running; }
bool bleConnected() { return connHandle != NO_CONNECTION; }
uint32_t blePin() { return pin; }
