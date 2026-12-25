#pragma once

#include <stddef.h>
#include <stdint.h>

// Meshtastic phone-app protocol over BLE: the stock Meshtastic app connects to
// this node like any other Meshtastic device - read/send text messages, browse
// the nodes and channels, watch delivery, battery and GPS position. The GATT
// service (6ba1b218-...) and its characteristics are created in ble.cpp; this
// module speaks the ToRadio/FromRadio protobufs (src/phone/phone_proto.cpp,
// hand-written like meshproto.h) and runs in bleService().
//
// Supported by the app: sending text / position / telemetry (it chooses the
// channel and packet id), the config handshake (channels, settings, node
// list), admin (get_channel / get_owner / get_config / get_module_config /
// get_device_metadata / set_owner / set_channel), heartbeats (queue status)
// and delivery status. Not supported: OTA over BLE (xmodem), the MQTT client
// proxy, PKI-encrypted DMs, traceroute.
//
// The app's characteristics are open (no passkey), as stock Meshtastic's
// default NO_PIN mode; the NUS console keeps its PIN. The app is reachable
// while Settings > Bluetooth is on; with it off, bleService() is not running
// and the connection drops.

void phoneBegin();      // register the mesh hooks; call once at boot
void phoneService();    // main loop: ToRadio in, FromRadio out (ble.cpp calls it)
void phoneReset();      // BLE switched off: drop the app session

// The NimBLE callbacks (run in the NimBLE task; these are thread-safe).
void phoneToRadioData(const uint8_t *buf, size_t len);  // the app wrote ToRadio
size_t phoneFromRadioPop(uint8_t *buf, size_t cap);     // the app reads FromRadio
uint32_t phoneFromRadioTotal();                         // FromNum counter

bool phoneConnected();  // the app asked for the config (a session is open)
