// mercury_probe: identifies an unknown ESP32-family board WITHOUT needing its schematic.
// Prints: chip model, revision, cores, flash size, MAC, PSRAM; then scans I2C on every safe pin pair and names the chips it finds
// (pressure sensors BMP280/BME280/BMP388/BMP390/BMP581/DPS310/MS5611/LPS22, IMUs MPU6050/ICM, magnetometers, OLED...).
// SAFETY: nothing may be connected to the board's output terminals (no e-matches, no servo) while this runs: it briefly pulls pins high.
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_chip_info.h>

#if defined(CONFIG_IDF_TARGET_ESP32C3)
static const int PINS[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};                 // 11-17 flash, 18/19 USB, 20/21 UART0
static const char *CHIP = "ESP32-C3";
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
static const int PINS[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47, 48};  // 19/20 USB, 26-37 flash/PSRAM
static const char *CHIP = "ESP32-S3";
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
static const int PINS[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 33, 34, 35, 36, 37, 38};
static const char *CHIP = "ESP32-S2";
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
static const int PINS[] = {1, 2, 3, 4, 5, 6, 7, 10, 11, 19, 21, 22, 23};    // Mercury V1: 20 = sensor power, 0/18 = battery sense
static const char *CHIP = "ESP32-C6";
#define SENSOR_EN 20                                                          // Mercury V1 VACC: must be HIGH or the sensors are off
#else
static const int PINS[] = {2, 4, 5, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};   // classic ESP32 (6-11 flash, 34-39 input only)
static const char *CHIP = "ESP32";
#endif
static const int NP = sizeof(PINS) / sizeof(PINS[0]);

static int rd8(uint8_t a, uint8_t r) {
  Wire.beginTransmission(a); Wire.write(r); if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((int)a, 1) != 1) return -1; return Wire.read();
}
static String nameOf(uint8_t a) {
  String s;
  if (a == 0x76 || a == 0x77) {
    int d0 = rd8(a, 0xD0), r0 = rd8(a, 0x00), dps = rd8(a, 0x0D);
    if (d0 == 0x58) s = "BMP280 pressure"; else if (d0 == 0x60) s = "BME280 pressure+humidity"; else if (d0 == 0x55) s = "BMP180 pressure";
    else if (r0 == 0x50) s = "BMP388 pressure"; else if (r0 == 0x60) s = "BMP390 pressure"; else if ((dps & 0xF0) == 0x10) s = "DPS310 pressure";
    else s = "pressure sensor, probably MS5611/MS5607 (no ID register)";
  } else if (a == 0x46 || a == 0x47) { int id = rd8(a, 0x01); s = id == 0x50 ? "BMP581 pressure" : id == 0x51 ? "BMP585 pressure" : "unknown device (ID 0x" + String(id, HEX) + ")";
  } else if (a == 0x5C || a == 0x5D) { int w = rd8(a, 0x0F); s = (w == 0xB1 || w == 0xB3) ? "LPS22 pressure" : "ST sensor (WHO_AM_I " + String(w, HEX) + ")"; }
  else if (a == 0x68 || a == 0x69) { int w = rd8(a, 0x75), b = rd8(a, 0x00); s = "IMU (MPU/ICM WHO_AM_I=0x" + String(w, HEX) + ", BMI reg0=0x" + String(b, HEX) + ")"; }
  else if (a == 0x6A || a == 0x6B) { int w = rd8(a, 0x0F); s = String(w == 0x6C ? "ST IMU LSM6DSO/DSO32" : "ST IMU LSM6") + " (WHO_AM_I 0x" + String(w, HEX) + ")"; }
  else if (a == 0x18 || a == 0x19) s = "accelerometer (LIS3DH / H3LIS / BMA)";
  else if (a == 0x1C || a == 0x1E) s = "magnetometer (LIS3MDL / QMC / HMC)";
  else if (a == 0x3C || a == 0x3D) s = "OLED display";
  else if (a == 0x50 || a == 0x57) s = "EEPROM / FRAM";
  else s = "unknown device";
  return s;
}

void setup() {
  Serial.begin(115200);
#ifdef SENSOR_EN
  pinMode(SENSOR_EN, OUTPUT); digitalWrite(SENSOR_EN, HIGH);                  // power the sensors first
#endif
  delay(2500);
  Serial.println("\n===== MERCURY PROBE: copy everything below and send it back =====");
  esp_chip_info_t ci; esp_chip_info(&ci);
  Serial.printf("chip: %s (model %d) rev %d, cores %d\n", CHIP, ci.model, ci.revision, ci.cores);
  Serial.printf("flash: %u bytes, PSRAM: %u bytes, CPU %u MHz\n", ESP.getFlashChipSize(), ESP.getPsramSize(), ESP.getCpuFreqMHz());
  WiFi.mode(WIFI_STA); Serial.print("MAC: "); Serial.println(WiFi.macAddress());
  Serial.println("scanning I2C on every safe pin pair (SDA,SCL)...");
  int found = 0;
  for (int i = 0; i < NP; i++) for (int j = 0; j < NP; j++) {
    if (i == j) continue;
    Wire.end(); Wire.begin(PINS[i], PINS[j], 100000); Wire.setTimeOut(5);
    String line; int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
      Wire.beginTransmission(a);
      if (Wire.endTransmission() == 0) { line += "   0x" + String(a, HEX) + " " + nameOf(a) + "\n"; n++; }
    }
    if (n > 0 && n < 20) { Serial.printf("SDA=GPIO%d SCL=GPIO%d -> %d device(s)\n", PINS[i], PINS[j], n); Serial.print(line); found++; }
  }
  Wire.end();
  if (!found) Serial.println("no I2C devices found (the sensor may be on SPI: send a close-up photo of the board, both sides)");
  Serial.println("===== END OF PROBE =====");
}
void loop() { delay(1000); }
