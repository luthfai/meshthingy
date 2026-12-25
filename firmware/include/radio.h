#pragma once

// SX1262 LoRa radio (U4 · HT-RA62): probed over SPI at boot (its version string
// for System > Peripherals) and put to sleep. The mesh (include/mesh.h) then
// takes it over through RadioLib if Settings allow.

bool radioBegin();          // true if the chip answered
bool radioOk();
const char *radioVersion();  // e.g. "SX1261 V2D 2D02", or why it failed
