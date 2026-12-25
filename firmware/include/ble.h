#pragma once

#include <stdint.h>

// Bluetooth LE (NimBLE): a Nordic UART Service console for a phone terminal
// app ("Serial Bluetooth Terminal", nRF Connect, ...), plus the standard
// Battery Service. Typed lines go to the primary mesh channel, "/help" lists
// commands (/ch, /dm, /channels, /nodes, /msgs, /status), and mesh messages
// arrive as lines. Pairing asks for the 6-digit PIN shown in Mesh > Status.
// While Bluetooth is on the board doesn't light-sleep (the link would drop),
// so it uses more battery.

void bleBegin();          // starts it if Settings > Bluetooth is on
void bleApplySettings();  // after the setting changes
void bleService();        // queued commands, battery level
bool bluetoothOn();
bool bleConnected();
uint32_t blePin();
