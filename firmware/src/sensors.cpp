#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_BME280.h>
#include <TinyGPSPlus.h>
#include "pins.h"
#include "sensors.h"

static const uint8_t BME280_ADDR  = 0x76;
static const uint8_t LIS3DSH_ADDR = 0x1D;
static const uint32_t GPS_BAUD    = 9600;  // ATGM336H factory default
static const uint32_t BME_PERIOD_MS = 1000, BME_FAST_MS = 200;
static bool bmeFast = false;

// LIS3DSH registers
static const uint8_t LIS_WHO_AM_I  = 0x0F;  // reads 0x3F
static const uint8_t LIS_CS_X      = 0x13;  // constant shift X/Y/Z, state machines only
static const uint8_t LIS_CTRL_REG4 = 0x20;
static const uint8_t LIS_CTRL_REG2 = 0x22;  // SM2 control
static const uint8_t LIS_CTRL_REG3 = 0x23;
static const uint8_t LIS_CTRL_REG5 = 0x24;
static const uint8_t LIS_CTRL_REG6 = 0x25;
static const uint8_t LIS_OUT_X_L   = 0x28;
static const uint8_t LIS_ST1_2     = 0x60;  // SM2 program
static const uint8_t LIS_THRS1_2   = 0x77;
static const uint8_t LIS_MASK2_B   = 0x79;
static const uint8_t LIS_MASK2_A   = 0x7A;
static const uint8_t LIS_SETT2     = 0x7B;
static const uint8_t LIS_OUTS2     = 0x7F;  // reading it clears a latched SM2 interrupt
static const float   LIS_MG_PER_LSB = 0.06f;  // at +/-2 g
static const uint8_t LIS_ODR_100HZ = 0x67;   // X/Y/Z on
static const uint8_t LIS_ODR_12HZ  = 0x37;   // 12.5 Hz, enough to notice a pick-up

static Adafruit_BME280 bme;
static bool bmeOk = false;
static bool accelOk = false;
static Readings r = {};
static uint32_t bmeReadAt = 0;

static HardwareSerial gpsSerial(1);
static TinyGPSPlus gps;
static bool gpsRaw = false;
static bool gpsOn = false;
static volatile uint32_t ppsCount = 0;

static void IRAM_ATTR onPps() { ppsCount++; }

// U8g2 switches the bus to OLED_I2C_HZ for every transfer, so set it back first.
static void sensorBusSpeed() { Wire.setClock(SENSOR_I2C_HZ); }

static bool i2cWrite(uint8_t addr, uint8_t reg, uint8_t val) {
  sensorBusSpeed();
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool i2cRead(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
  sensorBusSpeed();
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (uint8_t)len) != len) return false;
  for (size_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

static void beginBme() {
  uint8_t id = 0;
  if (!i2cRead(BME280_ADDR, 0xD0, &id, 1)) {
    Serial.println("BME280:  no response at 0x76");
    return;
  }
  if (id == 0x58) {
    Serial.println("BME280:  chip ID 0x58 - this is a BMP280 (no humidity)");
    return;
  }
  bmeOk = bme.begin(BME280_ADDR, &Wire);
  // Forced mode, 1x oversampling: the "weather monitoring" setup from the
  // datasheet. It sleeps between reads, so it neither drains the battery nor
  // warms itself up.
  if (bmeOk) {
    bme.setSampling(Adafruit_BME280::MODE_FORCED, Adafruit_BME280::SAMPLING_X1,
                    Adafruit_BME280::SAMPLING_X1, Adafruit_BME280::SAMPLING_X1,
                    Adafruit_BME280::FILTER_OFF);
  }
  Serial.printf("BME280:  chip ID 0x%02X, %s\n", id, bmeOk ? "OK" : "init failed");
}

static void beginAccel() {
  uint8_t id = 0;
  if (!i2cRead(LIS3DSH_ADDR, LIS_WHO_AM_I, &id, 1)) {
    Serial.println("LIS3DSH: no response at 0x1D");
    return;
  }
  if (id != 0x3F) {
    Serial.printf("LIS3DSH: unexpected WHO_AM_I 0x%02X (want 0x3F)\n", id);
    return;
  }
  accelOk = i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG4, LIS_ODR_100HZ)
         && i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG5, 0x00)    // +/-2 g
         && i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG6, 0x10);   // register auto-increment
  pinMode(PIN_ACCEL_INT, INPUT);
  Serial.printf("LIS3DSH: WHO_AM_I 0x3F, %s\n", accelOk ? "OK" : "config failed");
}

static void beginGps() {
  pinMode(PIN_GPS_RESET, OUTPUT);
  digitalWrite(PIN_GPS_RESET, LOW);
  delay(10);
  digitalWrite(PIN_GPS_RESET, HIGH);
  pinMode(PIN_GPS_EN, OUTPUT);
  gpsPower(true);

  pinMode(PIN_GPS_PPS, INPUT);
  attachInterrupt(PIN_GPS_PPS, onPps, RISING);

  // A full second of NMEA, so a slow screen redraw can't overflow it.
  gpsSerial.setRxBufferSize(1024);
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
  Serial.println("GPS:     UART started at 9600, waiting for NMEA");
}

void gpsPower(bool on) {
  gpsOn = on;
  digitalWrite(PIN_GPS_EN, on ? HIGH : LOW);
}

bool gpsPowered() { return gpsOn; }

bool gpsHasFix() { return gps.location.isValid() && gps.location.age() < 5000; }

void i2cScan() {
  Serial.print("I2C scan:");
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf(" 0x%02X", addr);
      found++;
    }
  }
  Serial.println(found ? "" : " nothing found (check pull-ups / solder)");
}

void gpsToggleRaw() {
  gpsRaw = !gpsRaw;
  Serial.printf("Raw NMEA echo %s\n", gpsRaw ? "on" : "off");
}

void sensorsBegin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 100000);
  i2cScan();
  beginBme();
  beginAccel();
  beginGps();
}

void sensorsUpdate() {
  while (gpsSerial.available()) {
    char c = gpsSerial.read();
    gps.encode(c);
    if (gpsRaw) Serial.write(c);
  }
}

bool gpsUtc(struct tm &utc) {
  if (!gps.date.isValid() || !gps.time.isValid() || gps.time.age() > 1500 || gps.date.year() < 2024) {
    return false;
  }
  utc = {};
  utc.tm_year = gps.date.year() - 1900;
  utc.tm_mon = gps.date.month() - 1;
  utc.tm_mday = gps.date.day();
  utc.tm_hour = gps.time.hour();
  utc.tm_min = gps.time.minute();
  utc.tm_sec = gps.time.second();
  return true;
}

bool accelReadG(float &x, float &y, float &z) {
  uint8_t raw[6];
  if (!accelOk || !i2cRead(LIS3DSH_ADDR, LIS_OUT_X_L, raw, sizeof raw)) return false;
  x = (int16_t)(raw[1] << 8 | raw[0]) * LIS_MG_PER_LSB / 1000.0f;
  y = (int16_t)(raw[3] << 8 | raw[2]) * LIS_MG_PER_LSB / 1000.0f;
  z = (int16_t)(raw[5] << 8 | raw[4]) * LIS_MG_PER_LSB / 1000.0f;
  return true;
}

void accelPowerDown() {
  if (accelOk) i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG4, 0x00);  // ODR 0 = power down; sensorsBegin() restarts it
}

bool accelWakeArm(uint8_t threshold) {
  uint8_t raw[6], outs;
  if (!accelOk || !i2cRead(LIS3DSH_ADDR, LIS_OUT_X_L, raw, sizeof raw)) return false;

  // The state machines work on the high byte of each axis. With RADI + D_CS
  // they see (sample - CS), so loading the current pose into CS_X/Y/Z cancels
  // gravity and leaves only movement away from it.
  static const uint8_t program[] = {
      0x05,  // NOP / GNTH1: next state once any axis exceeds THRS1
      0x11,  // CONT: raise the interrupt, restart
  };
  bool ok = i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG2, 0x00)
         && i2cWrite(LIS3DSH_ADDR, LIS_CS_X, raw[1])
         && i2cWrite(LIS3DSH_ADDR, LIS_CS_X + 1, raw[3])
         && i2cWrite(LIS3DSH_ADDR, LIS_CS_X + 2, raw[5])
         && i2cWrite(LIS3DSH_ADDR, LIS_ST1_2, program[0])
         && i2cWrite(LIS3DSH_ADDR, LIS_ST1_2 + 1, program[1])
         && i2cWrite(LIS3DSH_ADDR, LIS_THRS1_2, threshold)
         && i2cWrite(LIS3DSH_ADDR, LIS_MASK2_B, 0xFC)   // +/-X, +/-Y, +/-Z
         && i2cWrite(LIS3DSH_ADDR, LIS_MASK2_A, 0xFC)
         && i2cWrite(LIS3DSH_ADDR, LIS_SETT2, 0x19)     // RADI, D_CS, SITR
         && i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG3, 0x48) // INT1 on, active high, latched
         && i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG4, LIS_ODR_12HZ)
         && i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG2, 0x01) // SM2 on, to INT1
         && i2cRead(LIS3DSH_ADDR, LIS_OUTS2, &outs, 1);
  if (!ok) return false;

  // A few samples at rest must not trip it, or the chip would never sleep.
  delay(250);
  i2cRead(LIS3DSH_ADDR, LIS_OUTS2, &outs, 1);
  delay(250);
  if (accelIntActive()) {
    accelWakeDisarm();
    return false;
  }
  return true;
}

void accelWakeDisarm() {
  uint8_t outs;
  if (!accelOk) return;
  i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG2, 0x00);
  i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG3, 0x00);
  i2cRead(LIS3DSH_ADDR, LIS_OUTS2, &outs, 1);
  i2cWrite(LIS3DSH_ADDR, LIS_CTRL_REG4, LIS_ODR_100HZ);
}

void sensorsFastWeather(bool on) { bmeFast = on; }

bool accelIntActive() { return accelOk && digitalRead(PIN_ACCEL_INT) == HIGH; }

const Readings &sensorsRead() {
  r.bmeOk = bmeOk;
  if (bmeOk && (bmeReadAt == 0 || millis() - bmeReadAt >= (bmeFast ? BME_FAST_MS : BME_PERIOD_MS))) {
    bmeReadAt = millis();
    sensorBusSpeed();
    if (bme.takeForcedMeasurement()) {
      r.tempC = bme.readTemperature();
      r.humidity = bme.readHumidity();
      r.pressureHpa = bme.readPressure() / 100.0f;
    }
  }

  uint8_t raw[6];
  r.accelOk = accelOk && i2cRead(LIS3DSH_ADDR, LIS_OUT_X_L, raw, sizeof raw);
  if (r.accelOk) {
    r.ax = (int16_t)(raw[1] << 8 | raw[0]) * LIS_MG_PER_LSB / 1000.0f;
    r.ay = (int16_t)(raw[3] << 8 | raw[2]) * LIS_MG_PER_LSB / 1000.0f;
    r.az = (int16_t)(raw[5] << 8 | raw[4]) * LIS_MG_PER_LSB / 1000.0f;
    r.accelInt = digitalRead(PIN_ACCEL_INT);
  }

  r.gpsOn = gpsOn;
  r.gpsChars = gps.charsProcessed();
  r.gpsSentences = gps.passedChecksum();
  r.gpsBad = gps.failedChecksum();
  r.gpsPps = ppsCount;
  r.gpsSats = gps.satellites.isValid() ? gps.satellites.value() : 0;
  // A fix older than a few seconds (GPS switched off, lost sky) doesn't count.
  r.gpsFix = gps.location.isValid() && gps.location.age() < 5000;
  r.fixAgeMs = gps.location.isValid() ? gps.location.age() : UINT32_MAX;
  if (gps.location.isValid()) {
    r.lat = gps.location.lat();
    r.lng = gps.location.lng();
    r.altM = gps.altitude.meters();
  }
  r.speedOk = gps.speed.isValid() && gps.speed.age() < 5000;
  r.speedKmh = r.speedOk ? gps.speed.kmph() : 0;
  r.courseOk = gps.course.isValid() && gps.course.age() < 5000;
  r.courseDeg = r.courseOk ? gps.course.deg() : 0;
  r.hdop = gps.hdop.isValid() ? gps.hdop.hdop() : 99.9f;
  r.gpsTimeOk = gps.time.isValid();
  if (r.gpsTimeOk) {
    r.hour = gps.time.hour();
    r.minute = gps.time.minute();
    r.second = gps.time.second();
  }
  return r;
}

void sensorsReport() {
  if (bmeOk) {
    Serial.printf("  BME280  T=%.2f C  RH=%.1f %%  P=%.2f hPa\n", r.tempC, r.humidity, r.pressureHpa);
  }
  if (accelOk) {
    if (r.accelOk) {
      Serial.printf("  LIS3DSH x=%+.2f y=%+.2f z=%+.2f g  int=%d\n", r.ax, r.ay, r.az, r.accelInt);
    } else {
      Serial.println("  LIS3DSH read failed");
    }
  }

  Serial.printf("  GPS     chars=%lu sentences=%lu bad=%lu pps=%lu sats=%lu",
                r.gpsChars, r.gpsSentences, r.gpsBad, r.gpsPps, r.gpsSats);
  if (r.gpsFix) {
    Serial.printf(" fix %.6f, %.6f alt=%.1fm", r.lat, r.lng, r.altM);
  } else {
    Serial.print(" no fix");
  }
  if (r.gpsTimeOk) {
    Serial.printf(" %02d:%02d:%02d UTC", r.hour, r.minute, r.second);
  }
  Serial.println();
}
