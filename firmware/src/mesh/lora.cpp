// SX1262 driver for the mesh (see lora.h). Settings follow Meshtastic's
// SX126xInterface: 140 mA current limit, DIO2 as the RF switch, boosted RX gain,
// a 1.8 V TCXO on DIO3 (retried without one, for crystal modules).
#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>
#include "lora.h"
#include "meshproto.h"
#include "pins.h"

namespace {

constexpr float TCXO_VOLTS = 1.8f;
constexpr float CURRENT_LIMIT_MA = 140;
constexpr uint16_t RX_MIN_SYMBOLS = 8;  // preamble symbols to catch while duty cycling

SX1262 *radio = nullptr;
Module *mod = nullptr;  // ours, for the register writes RadioLib keeps protected
float frequency = 0;
bool ready = false;
bool transmitting = false;
uint32_t txStartedAt = 0, txTimeoutMs = 0;

// The raw SX126x IRQ bits for the diagnostics. The preamble flag is enabled on
// top of RadioLib's defaults; DIO1 still only rises on RX done.
constexpr uint32_t IRQ_SAMPLED = RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID |
                                 RADIOLIB_SX126X_IRQ_HEADER_ERR;
constexpr RadioLibIrqFlags_t RX_FLAGS = RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED);
constexpr uint32_t SAMPLE_MS = 100, WINDOW_MS = 30000;
LoraDiag diag = {};
uint32_t sampledAt = 0, windowAt = 0;
float windowMin = 0, windowMax = -200;

void countFlags(uint32_t f) {
  if (f & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED) diag.preambles++;
  if (f & RADIOLIB_SX126X_IRQ_HEADER_VALID) diag.headers++;
  if (f & RADIOLIB_SX126X_IRQ_HEADER_ERR) diag.headerErrs++;
}

// As Meshtastic 2.7: the undocumented SX1262 register patch Heltec / Semtech
// recommend for RX sensitivity (bit 0 of 0x8B5). A Calibrate clears it.
void applyRxPatch() {
  if (mod->SPIsetRegValue(0x8B5, 0x01, 0, 0) != RADIOLIB_ERR_NONE) Serial.println("LoRa:    0x8B5 RX patch failed");
}

// As Meshtastic 2.7 (SX126xInterface::resetAGC), every 60 s: the SX1262's AGC
// can get stuck at a low gain and leave the receiver half deaf (a noise floor
// reading below the thermal floor, weak packets, CRC errors) until reset. A
// standby / receive cycle doesn't reset it; a warm sleep + full calibration does.
constexpr uint32_t AGC_RESET_MS = 60000;
uint32_t agcResetAt = 0;
uint32_t agcResets = 0;

void resetAgc() {
  // never mid-packet: a preamble or header seen means a packet may be arriving
  if (radio->getIrqFlags() & (RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID)) return;
  agcResetAt = millis();
  radio->sleep(true);  // warm: keeps the configuration
  radio->standby(RADIOLIB_SX126X_STANDBY_RC, true);
  uint8_t cal = RADIOLIB_SX126X_CALIBRATE_ALL;
  mod->SPIwriteStream(RADIOLIB_SX126X_CMD_CALIBRATE, &cal, 1, true, false);
  delay(5);
  for (uint32_t t = millis(); digitalRead(PIN_LORA_BUSY) && millis() - t < 50;) delay(1);
  if (!digitalRead(PIN_LORA_BUSY)) {
    radio->calibrateImage(frequency);  // Calibrate(0x7F) assumes 902-928 MHz
    radio->setDio2AsRfSwitch(true);
    radio->setRxBoostedGainMode(true);
    applyRxPatch();
    agcResets++;
  } else {
    Serial.println("LoRa:    AGC reset: calibration did not finish");
  }
  loraStartReceive();
}

// Every 100 ms while receiving: latched preamble / header flags, and the RSSI.
void sample() {
  uint32_t now = millis();
  if (now - sampledAt < SAMPLE_MS) return;
  sampledAt = now;
  uint32_t f = radio->getIrqFlags() & IRQ_SAMPLED;
  if (f) {
    countFlags(f);
    radio->clearIrqFlags(f);
  }
  diag.rssiNow = radio->getRSSI(false);
  if (diag.rssiNow < windowMin || windowMin == 0) windowMin = diag.rssiNow;
  if (diag.rssiNow > windowMax) windowMax = diag.rssiNow;
  if (now - windowAt >= WINDOW_MS) {
    windowAt = now;
    diag.rssiFloor = windowMin;
    diag.rssiPeak = windowMax;
    windowMin = 0;
    windowMax = -200;
  }
}

}  // namespace

bool loraBegin(float freqMHz, float bwKHz, uint8_t sf, uint8_t cr, int8_t dbm) {
  if (!radio) {
    SPI.begin(PIN_LORA_SCK, PIN_LORA_MISO, PIN_LORA_MOSI, -1);  // no-op if radio.cpp did it
    pinMode(PIN_LORA_DIO1, INPUT);
    mod = new Module(PIN_LORA_CS, PIN_LORA_DIO1, PIN_LORA_RESET, PIN_LORA_BUSY, SPI,
                     SPISettings(2000000, MSBFIRST, SPI_MODE0));
    radio = new SX1262(mod);
  }
  transmitting = false;
  int16_t err = radio->begin(freqMHz, bwKHz, sf, cr, mt::SYNC_WORD, dbm, mt::PREAMBLE, TCXO_VOLTS, false);
  diag.tcxo = err == RADIOLIB_ERR_NONE;
  diag.tcxoErr = err;
  if (err != RADIOLIB_ERR_NONE) {
    // The HT-RA62 has a TCXO: on the crystal fallback it may have no clock at
    // all and hear nothing, even though init reports success.
    Serial.printf("LoRa:    init with the 1.8 V TCXO failed (%d), trying a crystal\n", err);
    err = radio->begin(freqMHz, bwKHz, sf, cr, mt::SYNC_WORD, dbm, mt::PREAMBLE, 0, false);
  }
  if (err == RADIOLIB_ERR_NONE) err = radio->setCurrentLimit(CURRENT_LIMIT_MA);
  if (err == RADIOLIB_ERR_NONE) err = radio->setDio2AsRfSwitch(true);
  if (err == RADIOLIB_ERR_NONE) err = radio->setCRC(2);
  if (err == RADIOLIB_ERR_NONE) err = radio->setRxBoostedGainMode(true);
  if (err == RADIOLIB_ERR_NONE) applyRxPatch();
  frequency = freqMHz;
  agcResetAt = millis();
  ready = err == RADIOLIB_ERR_NONE;
  Serial.printf("LoRa:    %.3f MHz, SF%u BW%.0f CR4/%u, %d dBm, %s: %s (%d)\n", freqMHz, sf, bwKHz, cr, dbm,
                diag.tcxo ? "TCXO 1.8 V" : "crystal", ready ? "OK" : "failed", err);
  if (ready) loraStartReceive();
  return ready;
}

void loraEnd() {
  if (radio && ready) radio->sleep(false);
  ready = false;
  transmitting = false;
}

bool loraReady() { return ready; }

void loraStartReceive() {
  if (!ready) return;
  int16_t err = radio->startReceiveDutyCycleAuto(mt::PREAMBLE, RX_MIN_SYMBOLS, RX_FLAGS);
  if (err != RADIOLIB_ERR_NONE) {
    Serial.printf("LoRa:    receive failed (%d)\n", err);
    radio->startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF, RX_FLAGS);  // continuous, at least
  }
}

LoraEvent loraPoll(uint8_t *buf, size_t &len, float &snr, float &rssi) {
  if (!ready) return LoraEvent::None;
  bool irq = digitalRead(PIN_LORA_DIO1) == HIGH;
  if (transmitting) {
    if (!irq && millis() - txStartedAt < txTimeoutMs) return LoraEvent::None;
    radio->finishTransmit();
    transmitting = false;
    loraStartReceive();
    return irq ? LoraEvent::Sent : LoraEvent::Error;
  }
  if (!irq) {
    sample();
    if (millis() - agcResetAt >= AGC_RESET_MS) resetAgc();
    return LoraEvent::None;
  }

  LoraEvent ev = LoraEvent::Error;
  uint32_t flags = radio->getIrqFlags();
  countFlags(flags);
  if (flags & RADIOLIB_SX126X_IRQ_RX_DONE) {
    diag.rxDone++;
    len = radio->getPacketLength();
    snr = radio->getSNR();
    rssi = radio->getRSSI();
    if (flags & RADIOLIB_SX126X_IRQ_CRC_ERR) {
      diag.crcErrs++;
      Serial.printf("LoRa:    CRC error, %u B, RSSI %.0f, SNR %.1f\n", (unsigned)len, rssi, snr);
    } else if (len >= mt::HEADER_LEN && len <= mt::MAX_PACKET && radio->readData(buf, len) == RADIOLIB_ERR_NONE) {
      ev = LoraEvent::Received;
      Serial.printf("LoRa:    rx %u B, RSSI %.0f, SNR %.1f\n", (unsigned)len, rssi, snr);
    } else {
      Serial.printf("LoRa:    rx %u B unreadable\n", (unsigned)len);
    }
  }
  loraStartReceive();  // also clears the interrupt flags
  return ev;
}

bool loraChannelFree() {
  if (!ready) return false;
  radio->standby();
  int16_t r = radio->scanChannel();
  return r != RADIOLIB_LORA_DETECTED;  // a failed scan counts as free, or we'd never send
}

bool loraTransmit(const uint8_t *buf, size_t len) {
  if (!ready) return false;
  int16_t err = radio->startTransmit(buf, len);
  if (err != RADIOLIB_ERR_NONE) {
    Serial.printf("LoRa:    transmit failed (%d)\n", err);
    loraStartReceive();
    return false;
  }
  transmitting = true;
  txStartedAt = millis();
  txTimeoutMs = loraAirtimeMs(len) * 2 + 1000;
  return true;
}

bool loraTransmitting() { return transmitting; }

uint32_t loraAirtimeMs(size_t len) { return radio ? radio->getTimeOnAir(len) / 1000 : 0; }

const LoraDiag &loraDiag() { return diag; }
