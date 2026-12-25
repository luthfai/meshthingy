#include <Arduino.h>
#include <SPI.h>
#include "pins.h"
#include "radio.h"

static const uint8_t CMD_GET_STATUS = 0xC0;
static const uint8_t CMD_READ_REGISTER = 0x1D;
static const uint8_t CMD_SET_SLEEP = 0x84;
static const uint16_t REG_VERSION = 0x0320;  // 16-byte version string

static bool ok = false;
static char version[24] = "not probed";

static bool waitReady(uint32_t ms) {
  uint32_t start = millis();
  while (digitalRead(PIN_LORA_BUSY) == HIGH) {
    if (millis() - start > ms) return false;
    delay(1);
  }
  return true;
}

static void transfer(uint8_t *buf, size_t len) {
  SPI.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
  digitalWrite(PIN_LORA_CS, LOW);
  SPI.transfer(buf, len);
  digitalWrite(PIN_LORA_CS, HIGH);
  SPI.endTransaction();
}

bool radioBegin() {
  pinMode(PIN_LORA_BUSY, INPUT);
  pinMode(PIN_LORA_DIO1, INPUT);
  SPI.begin(PIN_LORA_SCK, PIN_LORA_MISO, PIN_LORA_MOSI, -1);

  digitalWrite(PIN_LORA_RESET, LOW);
  delay(2);
  digitalWrite(PIN_LORA_RESET, HIGH);
  if (!waitReady(50)) {
    snprintf(version, sizeof version, "BUSY stuck high");
    Serial.println("SX1262:  BUSY stuck high after reset");
    return false;
  }

  uint8_t status[2] = {CMD_GET_STATUS, 0};
  transfer(status, sizeof status);
  uint8_t mode = (status[1] >> 4) & 7;  // 2 = STDBY_RC after reset

  uint8_t reg[4 + 16] = {CMD_READ_REGISTER, REG_VERSION >> 8, REG_VERSION & 0xFF, 0};
  waitReady(10);
  transfer(reg, sizeof reg);
  memcpy(version, reg + 4, 16);
  version[16] = 0;
  for (char *c = version; *c; c++) {
    if (*c < 32 || *c > 126) *c = '?';
  }

  ok = mode >= 2 && mode <= 6 && strncmp(version, "SX126", 5) == 0;
  if (!ok) snprintf(version, sizeof version, "no reply (status %02X)", status[1]);
  Serial.printf("SX1262:  %s\n", version);

  // Cold-start sleep: lowest current. Keeping NSS high keeps it asleep.
  waitReady(10);
  uint8_t sleep[2] = {CMD_SET_SLEEP, 0x00};
  transfer(sleep, sizeof sleep);
  return ok;
}

bool radioOk() { return ok; }

const char *radioVersion() { return version; }
