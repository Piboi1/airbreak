// baro.h - small drivers for the common rocket-altimeter pressure sensors: BMP280/BME280, BMP388/BMP390, BMP581/BMP585, MS5611/MS5607.
// The Mercury V1 (ESP32-C6) has a BMP388 (board revision 1) or a BMP581 (revision 3 and later), according to its stock firmware.
#pragma once
#include <Arduino.h>
#include <Wire.h>

class Baro {
 public:
  enum Type { NONE, BMP280, BMP3XX, BMP5XX, MS5611 } type = NONE;
  uint8_t addr = 0;
  float pressurePa = 0, tempC = 0;
  const char *name() { return type == BMP280 ? "BMP280/BME280" : type == BMP3XX ? "BMP388/BMP390" : type == BMP5XX ? "BMP581/BMP585" : type == MS5611 ? "MS5611" : "none"; }

  bool begin(uint8_t forceAddr) {
    const uint8_t cand[4] = {0x77, 0x76, 0x47, 0x46};     // 0x76/0x77: BMP280/388/390, MS5611;  0x46/0x47: BMP581/585
    for (int i = 0; i < 4; i++) {
      uint8_t a = forceAddr ? forceAddr : cand[i];
      Wire.beginTransmission(a); if (Wire.endTransmission() != 0) { if (forceAddr) break; continue; }
      addr = a;
      if (a == 0x46 || a == 0x47) {                        // BMP581 / BMP585: CHIP_ID register 0x01
        int id = rd8(0x01);
        if (id == 0x50 || id == 0x51) { type = BMP5XX; return initBmp5(); }
        if (forceAddr) break; continue;
      }
      int d0 = rd8(0xD0), r0 = rd8(0x00);
      if (d0 == 0x58 || d0 == 0x60) { type = BMP280; return initBmp280(); }
      if (r0 == 0x50 || r0 == 0x60) { type = BMP3XX; return initBmp3(); }
      type = MS5611; return initMs5611();
    }
    return false;
  }
  // call often; returns true when a new pressure value is ready. Readings outside 30-110 kPa (an I2C glitch) are dropped.
  bool update() {
    bool n = false;
    if (type == BMP280) n = readBmp280();
    else if (type == BMP3XX) n = readBmp3();
    else if (type == BMP5XX) n = readBmp5();
    else if (type == MS5611) n = stepMs5611();
    return n && pressurePa > 30000.0f && pressurePa < 110000.0f;
  }

 private:
  int rd8(uint8_t r) { Wire.beginTransmission(addr); Wire.write(r); if (Wire.endTransmission(false)) return -1; if (Wire.requestFrom((int)addr, 1) != 1) return -1; return Wire.read(); }
  bool rdN(uint8_t r, uint8_t *b, int n) { Wire.beginTransmission(addr); Wire.write(r); if (Wire.endTransmission(false)) return false; if (Wire.requestFrom((int)addr, n) != n) return false; for (int i = 0; i < n; i++) b[i] = Wire.read(); return true; }
  void wr8(uint8_t r, uint8_t v) { Wire.beginTransmission(addr); Wire.write(r); Wire.write(v); Wire.endTransmission(); }

  // ---------- BMP280 / BME280 (datasheet floating-point compensation) ----------
  uint16_t T1, P1; int16_t T2, T3, P2, P3, P4, P5, P6, P7, P8, P9; uint32_t tLast = 0;
  bool initBmp280() {
    uint8_t c[24]; if (!rdN(0x88, c, 24)) return false;
    auto u = [&](int i) { return (uint16_t)(c[i] | (c[i + 1] << 8)); }; auto s = [&](int i) { return (int16_t)u(i); };
    T1 = u(0); T2 = s(2); T3 = s(4); P1 = u(6); P2 = s(8); P3 = s(10); P4 = s(12); P5 = s(14); P6 = s(16); P7 = s(18); P8 = s(20); P9 = s(22);
    wr8(0xF5, 0x08);   // standby 0.5 ms, IIR filter x4
    wr8(0xF4, 0x57);   // temp x2, pressure x16, normal mode (~26 Hz)
    return true;
  }
  bool readBmp280() {
    if (millis() - tLast < 38) return false; tLast = millis();
    uint8_t b[6]; if (!rdN(0xF7, b, 6)) return false;
    int32_t ap = ((int32_t)b[0] << 12) | (b[1] << 4) | (b[2] >> 4), at = ((int32_t)b[3] << 12) | (b[4] << 4) | (b[5] >> 4);
    double v1 = (at / 16384.0 - T1 / 1024.0) * T2, v2 = (at / 131072.0 - T1 / 8192.0) * (at / 131072.0 - T1 / 8192.0) * T3;
    double tf = v1 + v2; tempC = tf / 5120.0;
    v1 = tf / 2.0 - 64000.0; v2 = v1 * v1 * P6 / 32768.0; v2 = v2 + v1 * P5 * 2.0; v2 = v2 / 4.0 + P4 * 65536.0;
    v1 = (P3 * v1 * v1 / 524288.0 + P2 * v1) / 524288.0; v1 = (1.0 + v1 / 32768.0) * P1;
    if (v1 == 0) return false;
    double p = 1048576.0 - ap; p = (p - v2 / 4096.0) * 6250.0 / v1;
    v1 = P9 * p * p / 2147483648.0; v2 = p * P8 / 32768.0; p = p + (v1 + v2 + P7) / 16.0;
    pressurePa = (float)p; return true;
  }

  // ---------- BMP388 / BMP390 (datasheet floating-point compensation) ----------
  double pt1, pt2, pt3, pp1, pp2, pp3, pp4, pp5, pp6, pp7, pp8, pp9, pp10, pp11;
  bool initBmp3() {
    uint8_t c[21]; if (!rdN(0x31, c, 21)) return false;
    auto u16 = [&](int i) { return (uint16_t)(c[i] | (c[i + 1] << 8)); };
    pt1 = u16(0) * 256.0; pt2 = u16(2) / 1073741824.0; pt3 = (int8_t)c[4] / 281474976710656.0;
    pp1 = ((int16_t)u16(5) - 16384) / 1048576.0; pp2 = ((int16_t)u16(7) - 16384) / 536870912.0;
    pp3 = (int8_t)c[9] / 4294967296.0; pp4 = (int8_t)c[10] / 137438953472.0; pp5 = u16(11) * 8.0; pp6 = u16(13) / 64.0;
    pp7 = (int8_t)c[15] / 256.0; pp8 = (int8_t)c[16] / 32768.0; pp9 = (int16_t)u16(17) / 281474976710656.0;
    pp10 = (int8_t)c[19] / 281474976710656.0; pp11 = (int8_t)c[20] / 36893488147419103232.0;
    wr8(0x1C, 0x03);   // pressure x8, temperature x1
    wr8(0x1D, 0x02);   // 50 Hz
    wr8(0x1F, 0x04);   // IIR coefficient 3
    wr8(0x1B, 0x33);   // pressure + temperature on, normal mode
    return true;
  }
  bool readBmp3() {
    int st = rd8(0x03); if (st < 0 || !(st & 0x20)) return false;   // pressure data ready
    uint8_t b[6]; if (!rdN(0x04, b, 6)) return false;
    double rp = (double)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16));
    double rt = (double)((uint32_t)b[3] | ((uint32_t)b[4] << 8) | ((uint32_t)b[5] << 16));
    double d1 = rt - pt1, d2 = d1 * pt2, t = d2 + d1 * d1 * pt3; tempC = t;
    double o1 = pp5 + pp6 * t + pp7 * t * t + pp8 * t * t * t;
    double o2 = rp * (pp1 + pp2 * t + pp3 * t * t + pp4 * t * t * t);
    double o3 = rp * rp * (pp9 + pp10 * t) + rp * rp * rp * pp11;
    pressurePa = (float)(o1 + o2 + o3); return true;
  }

  // ---------- BMP581 / BMP585 (compensated inside the chip: no calibration maths needed) ----------
  bool initBmp5() {
    wr8(0x7E, 0xB6); delay(3);                             // soft reset
    int st = rd8(0x28);                                    // STATUS: bit1 NVM ready, bit2 NVM error
    if (st < 0 || !(st & 0x02) || (st & 0x04)) return false;
    rd8(0x27);                                             // INT_STATUS: read once to clear the power-on flag
    wr8(0x37, 0x80);                                       // standby (deep standby off) while configuring
    delay(3);
    wr8(0x30, 0x0B);                                       // DSP_CONFIG: filtered pressure + temperature in the data registers
    wr8(0x31, 0x02 << 3);                                  // DSP_IIR: pressure IIR coefficient 3 (like the BMP388 setting), temperature off
    wr8(0x36, 0x40 | (0x03 << 3));                         // OSR_CONFIG: pressure on, pressure x8, temperature x1
    wr8(0x37, 0x80 | (0x0F << 2) | 0x01);                  // ODR_CONFIG: 50 Hz, normal mode
    tLast = millis() + 40;                                 // first read only after the first conversions are done
    return true;
  }
  bool readBmp5() {
    if ((int32_t)(millis() - tLast) < 20) return false; tLast = millis();   // 50 Hz
    uint8_t b[6]; if (!rdN(0x1D, b, 6)) return false;                  // TEMP_XLSB..MSB, PRESS_XLSB..MSB
    int32_t rt = (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16)); if (rt & 0x800000) rt -= 0x1000000;
    uint32_t rp = (uint32_t)b[3] | ((uint32_t)b[4] << 8) | ((uint32_t)b[5] << 16);
    if (rp == 0) return false;                                         // no measurement yet
    tempC = rt / 65536.0f; pressurePa = rp / 64.0f; return true;
  }

  // ---------- MS5611 / MS5607 (datasheet first-order compensation; non-blocking D1/D2 conversions) ----------
  uint16_t C[7]; uint32_t D1 = 0, D2 = 0; int phase = 0; uint32_t tConv = 0;
  void cmd(uint8_t c) { Wire.beginTransmission(addr); Wire.write(c); Wire.endTransmission(); }
  uint32_t adc() { if (!(Wire.beginTransmission(addr), Wire.write(0x00), Wire.endTransmission() == 0)) return 0; if (Wire.requestFrom((int)addr, 3) != 3) return 0; uint32_t v = Wire.read(); v = (v << 8) | Wire.read(); v = (v << 8) | Wire.read(); return v; }
  bool initMs5611() {
    cmd(0x1E); delay(5);
    for (int i = 1; i <= 6; i++) { uint8_t b[2]; if (!rdN(0xA0 + 2 * i, b, 2)) return false; C[i] = (b[0] << 8) | b[1]; }
    if (C[1] == 0 || C[1] == 0xFFFF) return false;
    cmd(0x58); tConv = millis(); phase = 0; return true;    // start D2 (temperature), OSR 4096
  }
  bool stepMs5611() {
    if (millis() - tConv < 10) return false;
    if (phase == 0) { D2 = adc(); cmd(0x48); tConv = millis(); phase = 1; return false; }   // got temp, start pressure
    D1 = adc(); cmd(0x58); tConv = millis(); phase = 0;
    int64_t dT = (int64_t)D2 - ((int64_t)C[5] << 8), TEMP = 2000 + ((dT * C[6]) >> 23);
    int64_t OFF = ((int64_t)C[2] << 16) + ((C[4] * dT) >> 7), SENS = ((int64_t)C[1] << 15) + ((C[3] * dT) >> 8);
    if (TEMP < 2000) { int64_t T2 = (dT * dT) >> 31, t = TEMP - 2000; OFF -= 5 * t * t / 2; SENS -= 5 * t * t / 4; TEMP -= T2; }
    tempC = TEMP / 100.0f; pressurePa = (float)((((int64_t)D1 * SENS >> 21) - OFF) >> 15); return true;
  }
};

// ---------- ST LSM6DSO32 accelerometer (only used to confirm a launch: motor ignition = a few g) ----------
class Imu {
 public:
  bool ok = false; uint8_t addr = 0x6B; float g = 0; uint32_t tHighG = 0; float gPeak = 0;
  bool begin(uint8_t a) {
    addr = a; int who = rd8(0x0F);
    if (who != 0x6C) return false;                         // LSM6DSO32 / LSM6DSO WHO_AM_I
    wr8(0x12, 0x44);                                       // CTRL3_C: block data update, register auto-increment
    wr8(0x10, 0x54);                                       // CTRL1_XL: 208 Hz, +-32 g (DSO32 full-scale code 01)
    ok = true; return true;
  }
  // call often; remembers when the acceleration last went above `thrG`
  void update(float thrG) {
    if (!ok) return;
    static uint32_t tRd = 0; if (millis() - tRd < 5) return; tRd = millis();
    Wire.beginTransmission(addr); Wire.write(0x28); if (Wire.endTransmission(false)) return;
    if (Wire.requestFrom((int)addr, 6) != 6) return;
    int16_t v[3]; for (int i = 0; i < 3; i++) { uint8_t lo = Wire.read(), hi = Wire.read(); v[i] = (int16_t)(lo | (hi << 8)); }
    const float s = 0.000976f;                             // g per count at +-32 g
    g = sqrtf((float)v[0] * v[0] + (float)v[1] * v[1] + (float)v[2] * v[2]) * s;
    if (g > thrG) tHighG = millis();
    if (g > gPeak) gPeak = g;
  }
 private:
  int rd8(uint8_t r) { Wire.beginTransmission(addr); Wire.write(r); if (Wire.endTransmission(false)) return -1; if (Wire.requestFrom((int)addr, 1) != 1) return -1; return Wire.read(); }
  void wr8(uint8_t r, uint8_t v) { Wire.beginTransmission(addr); Wire.write(r); Wire.write(v); Wire.endTransmission(); }
};
