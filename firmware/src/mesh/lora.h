#pragma once

// SX1262 (U4, HT-RA62) through RadioLib: duty-cycled receive (the radio sleeps
// between preamble sniffs, as Meshtastic does), channel activity detection and
// transmit. Polled through the DIO1 line rather than an interrupt, so it works
// the same awake and after light sleep, where DIO1 is a wake source.

#include <stddef.h>
#include <stdint.h>

bool loraBegin(float freqMHz, float bwKHz, uint8_t sf, uint8_t cr, int8_t dbm);
void loraEnd();  // radio to sleep (~1 uA)
bool loraReady();
void loraStartReceive();

enum class LoraEvent { None, Received, Sent, Error };
// What DIO1 reported. On Received, buf holds len bytes (at least 255 room).
LoraEvent loraPoll(uint8_t *buf, size_t &len, float &snr, float &rssi);
bool loraChannelFree();  // CAD; afterwards transmit, or call loraStartReceive()
bool loraTransmit(const uint8_t *buf, size_t len);  // starts it; loraPoll() reports Sent
bool loraTransmitting();
uint32_t loraAirtimeMs(size_t len);

// Receiver diagnostics (Mesh > Status, push for the radio page). Preambles,
// valid headers and header errors are sampled from the IRQ flags every 100 ms,
// so bursts can be under-counted; RX done / CRC errors are exact.
struct LoraDiag {
  bool tcxo;           // init with the 1.8 V TCXO worked (false = crystal fallback)
  int16_t tcxoErr;     // RadioLib error from the TCXO attempt, 0 if it worked
  uint32_t preambles, headers, headerErrs, rxDone, crcErrs;
  float rssiNow;               // instantaneous, dBm (in receive)
  float rssiFloor, rssiPeak;   // min / max over the last full 30 s window
};
const LoraDiag &loraDiag();
