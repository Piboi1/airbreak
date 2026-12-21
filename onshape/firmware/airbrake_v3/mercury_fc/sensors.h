// sensors.h - Mercury V1 sensors: pressure (BMP581, or BMP388/BMP390 on the first board revision) and the LSM6DSO32
// accelerometer. Only called from the flight task (one I2C user, no locking needed).
#pragma once
#include <Arduino.h>
#include <Wire.h>

class I2cDev {
 protected:
  uint8_t addr = 0;
  int rd8(uint8_t r) { Wire.beginTransmission(addr); Wire.write(r); if (Wire.endTransmission(false)) return -1; if (Wire.requestFrom((int)addr, 1) != 1) return -1; return Wire.read(); }
  bool rdN(uint8_t r, uint8_t *b, int n) { Wire.beginTransmission(addr); Wire.write(r); if (Wire.endTransmission(false)) return false; if (Wire.requestFrom((int)addr, n) != n) return false; for (int i = 0; i < n; i++) b[i] = Wire.read(); return true; }
  bool wr8(uint8_t r, uint8_t v) { Wire.beginTransmission(addr); Wire.write(r); Wire.write(v); return Wire.endTransmission() == 0; }
  static bool present(uint8_t a) { Wire.beginTransmission(a); return Wire.endTransmission() == 0; }
};

class Baro : public I2cDev {
 public:
  enum Type { NONE, BMP3XX, BMP5XX } type = NONE;
  float pressurePa = 0, tempC = 0;
  uint32_t errors = 0;
  const char *name() const { return type == BMP3XX ? "BMP388/BMP390" : type == BMP5XX ? "BMP581/BMP585" : "none"; }
  uint8_t address() const { return addr; }

  bool begin() {
    const uint8_t cand[4] = {0x47, 0x46, 0x77, 0x76};
    for (uint8_t a : cand) {
      if (!present(a)) continue;
      addr = a;
      if (a == 0x46 || a == 0x47) { int id = rd8(0x01); if ((id == 0x50 || id == 0x51) && initBmp5()) { type = BMP5XX; return true; } }
      else { int id = rd8(0x00); if ((id == 0x50 || id == 0x60) && initBmp3()) { type = BMP3XX; return true; } }
    }
    type = NONE; return false;
  }
  // poll often (every few ms); true when a NEW pressure value was read. Values outside 30-110 kPa are refused.
  bool poll() {
    bool n = type == BMP5XX ? pollBmp5() : type == BMP3XX ? pollBmp3() : false;
    if (n && (pressurePa < 30000.0f || pressurePa > 110000.0f)) { errors++; return false; }
    return n;
  }
  static float altitudeM(float p) { return 44330.0f * (1.0f - powf(p / 101325.0f, 0.1902949f)); }   // standard atmosphere

 private:
  // ---- BMP581/585: data ready flag, 50 Hz, pressure x8 oversampling, chip IIR OFF (our Kalman filter does the smoothing
  //      without the lag the chip filter would add) ----
  bool initBmp5() {
    wr8(0x7E, 0xB6); delay(3);                      // soft reset
    int st = rd8(0x28);                             // STATUS: bit1 NVM ready, bit2 NVM error
    if (st < 0 || !(st & 0x02) || (st & 0x04)) return false;
    rd8(0x27);                                      // clear power-on flag
    wr8(0x37, 0x80); delay(3);                      // standby while configuring
    wr8(0x31, 0x00);                                // DSP_IIR: bypass
    wr8(0x36, 0x40 | (0x03 << 3));                  // OSR_CONFIG: pressure on, pressure x8, temperature x1
    wr8(0x15, 0x01);                                // INT_SOURCE: data-ready flag in INT_STATUS
    wr8(0x37, 0x80 | (0x0F << 2) | 0x01);           // ODR_CONFIG: 50 Hz, normal mode
    return true;
  }
  bool pollBmp5() {
    int is = rd8(0x27); if (is < 0) { errors++; return false; }
    if (!(is & 0x01)) return false;
    uint8_t b[6]; if (!rdN(0x1D, b, 6)) { errors++; return false; }
    int32_t rt = (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16)); if (rt & 0x800000) rt -= 0x1000000;
    uint32_t rp = (uint32_t)b[3] | ((uint32_t)b[4] << 8) | ((uint32_t)b[5] << 16);
    if (rp == 0) return false;
    tempC = rt / 65536.0f; pressurePa = rp / 64.0f; return true;
  }
  // ---- BMP388/390: datasheet floating-point compensation, 50 Hz, x8, chip IIR off ----
  float pt1, pt2, pt3, pp1, pp2, pp3, pp4, pp5, pp6, pp7, pp8, pp9, pp10, pp11;
  bool initBmp3() {
    uint8_t c[21]; if (!rdN(0x31, c, 21)) return false;
    auto u16 = [&](int i) { return (uint16_t)(c[i] | (c[i + 1] << 8)); };
    pt1 = u16(0) * 256.0f; pt2 = u16(2) / 1073741824.0f; pt3 = (int8_t)c[4] / 281474976710656.0f;
    pp1 = ((int16_t)u16(5) - 16384) / 1048576.0f; pp2 = ((int16_t)u16(7) - 16384) / 536870912.0f;
    pp3 = (int8_t)c[9] / 4294967296.0f; pp4 = (int8_t)c[10] / 137438953472.0f; pp5 = u16(11) * 8.0f; pp6 = u16(13) / 64.0f;
    pp7 = (int8_t)c[15] / 256.0f; pp8 = (int8_t)c[16] / 32768.0f; pp9 = (int16_t)u16(17) / 281474976710656.0f;
    pp10 = (int8_t)c[19] / 281474976710656.0f; pp11 = (int8_t)c[20] / 36893488147419103232.0f;
    wr8(0x1C, 0x03); wr8(0x1D, 0x02); wr8(0x1F, 0x00); wr8(0x1B, 0x33);
    return true;
  }
  bool pollBmp3() {
    int st = rd8(0x03); if (st < 0) { errors++; return false; }
    if (!(st & 0x20)) return false;
    uint8_t b[6]; if (!rdN(0x04, b, 6)) { errors++; return false; }
    float rp = (float)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16));
    float rt = (float)((uint32_t)b[3] | ((uint32_t)b[4] << 8) | ((uint32_t)b[5] << 16));
    float d1 = rt - pt1, d2 = d1 * pt2, t = d2 + d1 * d1 * pt3; tempC = t;
    float o1 = pp5 + pp6 * t + pp7 * t * t + pp8 * t * t * t;
    float o2 = rp * (pp1 + pp2 * t + pp3 * t * t + pp4 * t * t * t);
    float o3 = rp * rp * (pp9 + pp10 * t) + rp * rp * rp * pp11;
    pressurePa = o1 + o2 + o3; return true;
  }
};

// LSM6DSO32: accelerometer only, 416 Hz, +-32 g. g = magnitude of the acceleration vector (1.0 at rest, ~0 in free fall).
class Imu : public I2cDev {
 public:
  bool ok = false; float g = 0, x = 0, y = 0, z = 0; uint32_t errors = 0;
  bool begin(uint8_t a = 0x6B) {
    addr = a; if (!present(a)) { addr = 0x6A; if (!present(addr)) return ok = false; }
    if (rd8(0x0F) != 0x6C) return ok = false;       // WHO_AM_I
    wr8(0x12, 0x44);                                // CTRL3_C: block data update, auto-increment
    wr8(0x10, 0x64);                                // CTRL1_XL: 416 Hz, +-32 g
    return ok = true;
  }
  bool read() {
    if (!ok) return false;
    uint8_t b[6]; if (!rdN(0x28, b, 6)) { errors++; return false; }
    const float s = 0.000976f;                      // g per count at +-32 g
    x = (int16_t)(b[0] | (b[1] << 8)) * s; y = (int16_t)(b[2] | (b[3] << 8)) * s; z = (int16_t)(b[4] | (b[5] << 8)) * s;
    g = sqrtf(x * x + y * y + z * z);
    return true;
  }
};
