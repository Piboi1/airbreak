// flight_log.h - flight recording. Every barometer sample goes into RAM during the flight (no flash writes on the way up:
// a flash write freezes this single-core chip for tens of ms). The RAM log is copied to flash (LittleFS, /f/NNN.bin) in
// pieces AFTER apogee, so a power cut at landing (it happened to the Pnut on flight 8) still keeps the ascent.
// On the pad the last 2 s are kept in a ring, so the log starts before liftoff.
#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include "flight_core.h"

struct __attribute__((packed)) LogRec {   // 32 bytes
  uint32_t t_ms;        // uptime
  int32_t  raw_cm;      // unfiltered height above pad
  int32_t  h_cm;        // filtered height
  int16_t  v_cms;       // vertical speed
  int16_t  a_dms2;      // vertical acceleration, 0.1 m/s^2
  uint16_t accel_cg;    // accelerometer magnitude, 0.01 g
  uint8_t  state;       // fc::State
  uint8_t  flags;       // bit0 release commanded, bit1 servo says released, bit2 servo link ok, bit3 baro ok, bit4 accel ok, bit5 simulation
  int32_t  pc_cm;       // predicted apogee without release
  int32_t  po_cm;       // predicted apogee if released now
  uint16_t k_e6;        // learned drag k * 1e6
  int16_t  temp_c10;    // sensor temperature, 0.1 C
};

struct LogHdr {                           // written and read only by this firmware
  uint32_t magic;       // 'ABL3'
  uint16_t version, recSize;
  uint16_t flightNo; uint8_t sim, pad0;
  uint32_t tLiftoff;
  float groundAlt;
  fc::Config cfg;
};
#define LOG_MAGIC 0x334C4241UL

class FlightLog {
 public:
  static const uint32_t PRE = 100;           // 2 s at 50 Hz kept from before liftoff
  LogRec *buf = nullptr; uint32_t cap = 0;
  volatile uint32_t n = 0;                   // records in the linear log (after liftoff)
  bool linear = false; uint32_t ringPos = 0, ringCount = 0;
  uint32_t decim = 0;

  // takes as much RAM as it can (up to 6000 samples = 2 min at 50 Hz) while leaving `keepFree` bytes for Wi-Fi and the web page
  bool begin(uint32_t keepFree) {
    for (uint32_t c = 6000; c >= 1000; c -= 250) {
      if (ESP.getMaxAllocHeap() < c * sizeof(LogRec) || ESP.getFreeHeap() < c * sizeof(LogRec) + keepFree) continue;
      buf = (LogRec *)malloc(c * sizeof(LogRec)); if (buf) { cap = c; return true; }
    }
    return false;
  }
  void clear() { n = 0; linear = false; ringPos = ringCount = 0; decim = 0; }
  // flight task: called for every sample. full50Hz = false after apogee + 10 s (then every 5th sample is kept)
  void add(const LogRec &r, bool full50Hz) {
    if (!buf) return;
    if (!linear) { buf[ringPos] = r; ringPos = (ringPos + 1) % PRE; if (ringCount < PRE) ringCount++; return; }
    if (!full50Hz && (decim++ % 5)) return;
    if (n < cap) { buf[n] = r; n = n + 1; }
  }
  // flight task: at liftoff, put the pre-launch ring in time order at the start and switch to the linear log
  void startLinear() {
    if (!buf || linear) return;
    static LogRec tmp[PRE];
    uint32_t start = (ringPos + PRE - ringCount) % PRE;
    for (uint32_t i = 0; i < ringCount; i++) tmp[i] = buf[(start + i) % PRE];
    memcpy(buf, tmp, ringCount * sizeof(LogRec));
    n = ringCount; linear = true;
  }
};

// ---- flash side (loop task only) ----
static inline String flightPath(uint16_t no, const char *ext) { char p[24]; snprintf(p, sizeof p, "/f/%03u.%s", no, ext); return String(p); }

// keep at least `need` bytes free by deleting the oldest flights
static inline void makeRoom(size_t need) {
  for (int guard = 0; guard < 50 && LittleFS.totalBytes() - LittleFS.usedBytes() < need; guard++) {
    File d = LittleFS.open("/f"); if (!d) return;
    int oldest = -1;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      String nm = f.name(); int no = nm.toInt();
      if (nm.endsWith(".bin") && (oldest < 0 || no < oldest)) oldest = no;
    }
    if (oldest < 0) return;
    LittleFS.remove(flightPath(oldest, "bin")); LittleFS.remove(flightPath(oldest, "txt"));
  }
}

// writes one record as a CSV line (heights also in feet to compare with the Pnut)
static inline int logCsvLine(char *o, size_t sz, const LogRec &r, uint32_t tLiftoff) {
  float t = (int32_t)(r.t_ms - tLiftoff) / 1000.0f;
  return snprintf(o, sz, "%.3f,%s,%.2f,%.2f,%.1f,%.2f,%.1f,%.2f,%.1f,%.1f,%.3f,%d,%d,%d,%.1f\n", t, fc::stateName(r.state),
                  r.raw_cm / 100.0f, r.h_cm / 100.0f, r.h_cm / 30.48f, r.v_cms / 100.0f, r.a_dms2 / 10.0f, r.accel_cg / 100.0f,
                  r.pc_cm / 100.0f, r.po_cm / 100.0f, r.k_e6 / 1000.0f, r.flags & 1, (r.flags >> 1) & 1, (r.flags >> 2) & 1, r.temp_c10 / 10.0f);
}
static const char LOG_CSV_HEADER[] =
    "time_s,state,h_raw_m,h_m,h_ft,v_ms,a_ms2,accel_g,pred_apogee_no_release_m,pred_apogee_if_release_now_m,k_e-3,release_cmd,servo_released,servo_link,temp_c\n";
