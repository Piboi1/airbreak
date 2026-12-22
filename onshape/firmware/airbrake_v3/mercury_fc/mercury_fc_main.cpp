#include <Arduino.h>
// Mercury V1 airbrake flight computer (airbrake v3).
//
//  * reads the pressure sensor (50 Hz) and accelerometer (200 Hz) in a high-priority flight task
//  * flight_core.h decides liftoff / burnout / apogee / landing and WHEN to release the airbrake (TIMER or PREDICT mode)
//  * tells the XIAO servo board over ESP-NOW (20 heartbeats a second; the XIAO also has a backup timer)
//  * records the flight in RAM and saves it to flash after apogee; download it as CSV from the phone page
//  * phone page: join Wi-Fi "AIRBRAKE-FC" (password airbrake123), it opens by itself or go to http://192.168.4.1
//
// Rules learned the hard way: nothing here ever disarms or stops recording because the radio link dropped; nothing writes
// to flash between liftoff and apogee; once in flight the only way back to SAFE is landing + pressing "back to SAFE".
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <Wire.h>
#include "ab_link.h"
#include "flight_core.h"
#include "sensors.h"
#include "flight_log.h"
#include "web_page.h"
#include "pad_wifi.h"

// ---------- Mercury V1 board ----------
const int PIN_SENSOR_EN = 20;       // sensor power switch (HIGH = on)
const int PIN_SDA = 21, PIN_SCL = 22;
const int PIN_VBAT = 0, PIN_VBAT_EN = 18;   // battery divider (x2), enabled by pulling GPIO18 LOW
const int PIN_LED = 2, NUM_LEDS = 4;        // WS2812 LEDs
const int PIN_LED_EN = 3;                   // LED power switch (HIGH = on); without it the LEDs stay dark
const int PIN_BOOT = 9;                     // BOOT button (LOW = pressed)
const char *AP_SSID = "AIRBRAKE-FC", *AP_PASS = "airbrake123";
static const uint8_t SERVO_MAC[6] = AB_SERVO_MAC;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

fc::Core core;                      // owned by the flight task
Baro baro; Imu imu;
FlightLog flog;
Preferences prefs;
WebServer web(80); DNSServer dns;
const char *FW_VERSION = "airbrake-v3 " __DATE__;

// ---------- servo board status (radio callback -> everyone) ----------
struct ServoStat { bool heard; uint32_t at; uint8_t released, lock, rel, why, flags, state; uint16_t cmdId; int rssi; uint32_t count; };
volatile ServoStat servo = {};
portMUX_TYPE servoMux = portMUX_INITIALIZER_UNLOCKED;
bool servoHeard() { return servo.heard && millis() - servo.at < 1000; }
// linked = works in BOTH directions: we hear the servo board, and it reports that it hears our heartbeats
bool servoLinked() { return servoHeard() && (servo.flags & 2); }

// ---------- snapshot of the flight state for the web page and Serial (flight task -> loop task) ----------
struct Snap {
  uint8_t state, mode, reason; bool release, sim, resumed, baroOk, imuOk;
  float h, v, a, hRaw, hMax, predClosed, predOpen, k, kSigma, accel, accelPeak, tempC, pressure;
  float sinceLiftoff, releaseT, releaseH, releaseV, burnoutT, apogeeT, landedT, multMeasured, kAtRelease, ground;
  uint32_t rejected;
  fc::Config cfg;
};
Snap snap; portMUX_TYPE snapMux = portMUX_INITIALIZER_UNLOCKED;
Snap getSnap() { Snap s; portENTER_CRITICAL(&snapMux); s = snap; portEXIT_CRITICAL(&snapMux); return s; }

// ---------- commands to the flight task ----------
enum Cmd : uint8_t { C_NONE, C_ARM, C_DISARM, C_SAFE, C_CFG, C_SIM };
volatile Cmd pendingCmd = C_NONE; fc::Config pendingCfg; volatile bool cmdDone = false; char cmdResult[96];
// ground commands to the servo board (sent by the flight task with the next heartbeats)
volatile uint8_t gcType = 0, gcA = 0, gcB = 0, gcRepeat = 0; uint16_t gcId = 0;

// ---------- flags for the loop task (flash writes happen there, never during the ascent) ----------
volatile bool wantSaveArmed = false, wantClearArmed = false, wantSaveCfg = false;
volatile bool flightStarted = false;      // a liftoff happened and the log is not fully saved yet
uint16_t flightNo = 1;                    // number of the flight being recorded / next flight
volatile uint32_t tLiftoffLog = 0;
bool simActive = false;

// ---------- persistent settings ----------
void loadCfg(fc::Config &c) {
  c.mode = prefs.getUChar("mode", c.mode); c.timer_s = prefs.getFloat("timer", c.timer_s);
  c.target_m = prefs.getFloat("target", c.target_m); c.k_closed = prefs.getFloat("k", c.k_closed);
  c.open_mult = prefs.getFloat("mult", c.open_mult); c.deploy_delay_s = prefs.getFloat("delay", c.deploy_delay_s);
  c.margin_m = prefs.getFloat("margin", c.margin_m); c.min_deploy_s = prefs.getFloat("mins", c.min_deploy_s);
  c.min_deploy_alt_m = prefs.getFloat("minalt", c.min_deploy_alt_m); c.backup_s = prefs.getFloat("backup", c.backup_s);
  c.launch_alt_m = prefs.getFloat("lalt", c.launch_alt_m); c.launch_vz = prefs.getFloat("lv", c.launch_vz);
  c.launch_g = prefs.getFloat("lg", c.launch_g); c.max_burn_s = prefs.getFloat("maxburn", c.max_burn_s);
}
void saveCfg(const fc::Config &c) {
  prefs.putUChar("mode", c.mode); prefs.putFloat("timer", c.timer_s); prefs.putFloat("target", c.target_m);
  prefs.putFloat("k", c.k_closed); prefs.putFloat("mult", c.open_mult); prefs.putFloat("delay", c.deploy_delay_s);
  prefs.putFloat("margin", c.margin_m); prefs.putFloat("mins", c.min_deploy_s); prefs.putFloat("minalt", c.min_deploy_alt_m);
  prefs.putFloat("backup", c.backup_s); prefs.putFloat("lalt", c.launch_alt_m); prefs.putFloat("lv", c.launch_vz);
  prefs.putFloat("lg", c.launch_g); prefs.putFloat("maxburn", c.max_burn_s);
}
// returns "" if fine, else what is wrong
String checkCfg(const fc::Config &c) {
  if (c.mode > fc::MODE_PREDICT) return "bad mode";
  if (!(c.timer_s >= 1.0f && c.timer_s <= 30)) return "timer must be 1-30 s";
  if (!(c.target_m >= 20 && c.target_m <= 3000)) return "target must be 66-9800 ft";
  if (!(c.k_closed >= 2e-4f && c.k_closed <= 2e-2f)) return "k must be 0.2-20 e-3";
  if (!(c.open_mult >= 1.2f && c.open_mult <= 20)) return "multiplier must be 1.2-20";
  if (!(c.deploy_delay_s >= 0 && c.deploy_delay_s <= 1.0f)) return "delay must be 0-1 s";
  if (!(c.margin_m >= -30 && c.margin_m <= 30)) return "margin must be -100..100 ft";
  if (!(c.min_deploy_s >= 0.5f && c.min_deploy_s <= 20)) return "earliest release must be 0.5-20 s";
  if (!(c.min_deploy_alt_m >= 0 && c.min_deploy_alt_m <= 1000)) return "lowest release height must be 0-3280 ft";
  if (!(c.backup_s == 0 || (c.backup_s >= 1 && c.backup_s <= 60))) return "backup must be 0 (off) or 1-60 s";
  if (!(c.launch_alt_m >= 3 && c.launch_alt_m <= 100)) return "launch height must be 10-330 ft";
  if (!(c.launch_vz >= 3 && c.launch_vz <= 50)) return "launch speed must be 3-50 m/s";
  if (!(c.launch_g >= 1.5f && c.launch_g <= 10)) return "launch g must be 1.5-10";
  if (!(c.max_burn_s >= 0.5f && c.max_burn_s <= 10)) return "max burn must be 0.5-10 s";
  return "";
}

// ---------- radio ----------
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!abValid(data, len) || !abMacMatch(info->src_addr, SERVO_MAC)) return;
  const AbMsg &m = *(const AbMsg *)data;
  if (m.type != AB_STATUS) return;
  portENTER_CRITICAL(&servoMux);
  servo.heard = true; servo.at = millis(); servo.released = m.release; servo.lock = m.a; servo.rel = m.b; servo.why = m.why;
  servo.flags = m.flags; servo.cmdId = m.cmd_id; servo.state = m.state; servo.rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0; servo.count = servo.count + 1;
  portEXIT_CRITICAL(&servoMux);
}
uint16_t txSeq = 0;
void sendHeartbeat(uint32_t now) {
  AbMsg m; memset(&m, 0, sizeof m);
  m.type = AB_HEARTBEAT; m.seq = ++txSeq; m.state = core.state; m.release = core.release ? 1 : 0;
  m.since_liftoff_ms = core.state >= fc::BOOST ? now - core.tLiftoff : 0xFFFFFFFFUL;
  m.backup_ms = (uint32_t)(core.backupSeconds() * 1000);
  m.alt_cm = (int32_t)lroundf(core.h * 100); m.vz_cms = (int16_t)constrain(lroundf(core.v * 100), -32000, 32000);
  abSeal(m); esp_now_send(BCAST, (uint8_t *)&m, sizeof m);
  if (gcRepeat) {                                   // ground command: repeated 5x with the same id (servo does it once)
    AbMsg g; memset(&g, 0, sizeof g);
    g.type = gcType; g.seq = ++txSeq; g.state = core.state; g.a = gcA; g.b = gcB; g.cmd_id = gcId;
    abSeal(g); esp_now_send(BCAST, (uint8_t *)&g, sizeof g); gcRepeat = gcRepeat - 1;
  }
}

// ---------- bench simulation (whole chain test: Mercury decides, XIAO really moves) ----------
struct Sim { float h = 0, v = 0, t = 0; bool open = false; uint32_t tOpenCmd = 0; float baseAlt = 0; } sim;
void simStep(fc::Sample &s, uint32_t now, float dt) {
  const float thrust = 72, burn = 1.05f, kc = 1.7e-3f;
  float k = kc;
  if (core.release) { if (!sim.tOpenCmd) sim.tOpenCmd = now; if (now - sim.tOpenCmd > 150) sim.open = true; }
  if (sim.open) k = kc * 4.5f;
  float th = (sim.t >= 2.0f && sim.t < 2.0f + burn) ? thrust : 0;
  for (int i = 0; i < 10; i++) {
    float d = dt / 10, acc = (sim.h <= 0 && th == 0) ? 0 : th - fc::G - k * sim.v * fabsf(sim.v);
    sim.v += acc * d; sim.h += sim.v * d;
    if (sim.t > 3 && sim.v < -15) sim.v = -15;     // chute (fast, to keep the bench test short)
    if (sim.h < 0) { sim.h = 0; sim.v = 0; }
  }
  sim.t += dt;
  s.alt_ok = true; s.alt_m = sim.baseAlt + sim.h + 0.15f * ((int)(esp_random() % 2001) - 1000) / 1000.0f;
  s.accel_ok = true; s.accel_g = (sim.h <= 0 && th == 0) ? 1.0f : fabsf(th - k * sim.v * fabsf(sim.v)) / fc::G;
}

// ---------- flight task ----------
String armProblem(const fc::Config &c) {
  if (!core.baroOk) return "pressure sensor not working";
  if (c.mode != fc::MODE_LOG_ONLY) {
    if (!servoHeard()) return "servo board not heard (power it on / check MACs)";
    if (!servoLinked()) return "servo board does not hear the Mercury (one-way link)";
    if (servo.released) return "servo board is RELEASED: put the fins back and press Relock";
  }
  return "";
}
void doCommands(uint32_t now) {
  Cmd c = pendingCmd; if (c == C_NONE) return;
  String r = "ok";
  if (c == C_ARM || c == C_SIM) {
    String p = core.state == fc::SAFE ? armProblem(core.cfg) : String("not SAFE");
    if (p.length()) r = "cannot arm: " + p;
    else {
      flog.clear(); core.arm(now); wantSaveArmed = (c == C_ARM);
      if (c == C_SIM) { simActive = true; sim = Sim(); sim.baseAlt = isnan(core.ground) ? 100 : core.ground; r = "simulation started: liftoff in 2 s"; }
      else r = "ARMED";
    }
  } else if (c == C_DISARM) {
    if (core.disarm()) { wantClearArmed = true; simActive = false; r = "disarmed"; } else r = "can only disarm on the pad";
  } else if (c == C_SAFE) {
    if (core.state == fc::LANDED || (core.state == fc::SAFE)) {
      if (flightStarted) r = "still saving the flight, try again in a few seconds";
      else { core.reset(); flog.clear(); simActive = false; wantClearArmed = true; r = "SAFE"; }
    } else r = "only after landing";
  } else if (c == C_CFG) {
    if (core.state != fc::SAFE) r = "settings can only change in SAFE";
    else { core.cfg = pendingCfg; wantSaveCfg = true; r = "saved"; }
  }
  strlcpy(cmdResult, r.c_str(), sizeof cmdResult); pendingCmd = C_NONE; cmdDone = true;
}
String runCmd(Cmd c) {
  cmdDone = false; pendingCmd = c;
  for (int i = 0; i < 100 && !cmdDone; i++) delay(5);
  return cmdDone ? String(cmdResult) : String("flight computer busy");
}

void flightTask(void *) {
  TickType_t last = xTaskGetTickCount();
  uint32_t lastStep = 0, lastHb = 0, lastBaroRetry = 0, lastP = 0;
  float accSum = 0; int accN = 0;
  uint8_t prevState = core.state;
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(5));
    uint32_t now = millis();
    doCommands(now);
    if (imu.read()) { accSum += imu.g; accN++; }
    bool newP = baro.poll();
    if (newP) lastP = now;
    // pressure sensor silent for 1 s (I2C hiccup, sensor reset by a voltage dip): set it up again
    if (now - lastP > 1000 && now - lastBaroRetry > 1000) { lastBaroRetry = now; baro.begin(); }

    fc::Sample s; s.t_ms = now;
    bool doStep = false;
    if (simActive) { if (now - lastStep >= 20) { simStep(s, now, lastStep ? (now - lastStep) / 1000.0f : 0.02f); doStep = true; } }
    else if (newP) { s.alt_ok = true; s.alt_m = Baro::altitudeM(baro.pressurePa); doStep = true; }
    else if (now - lastStep >= 40) doStep = true;      // keep running without pressure (accelerometer-only launch, timeouts)
    if (!doStep) continue;
    if (!simActive) { s.accel_ok = accN > 0; s.accel_g = accN ? accSum / accN : 0; }
    accSum = 0; accN = 0; lastStep = now;
    core.step(s);

    // state changes
    if (core.state != prevState) {
      if (core.state == fc::BOOST) { flog.startLinear(); tLiftoffLog = core.tLiftoff; flightStarted = true; }
      if (core.state == fc::LANDED) { wantClearArmed = true; }
      prevState = core.state;
    }
    // log
    LogRec r;
    r.t_ms = now; r.raw_cm = (int32_t)lroundf(core.hRaw * 100); r.h_cm = (int32_t)lroundf(core.h * 100);
    r.v_cms = (int16_t)constrain(lroundf(core.v * 100), -32000, 32000); r.a_dms2 = (int16_t)constrain(lroundf(core.a * 10), -32000, 32000);
    r.accel_cg = (uint16_t)constrain(lroundf(s.accel_g * 100), 0, 65535); r.state = core.state;
    r.flags = (core.release ? 1 : 0) | (servo.released ? 2 : 0) | (servoLinked() ? 4 : 0) | (core.baroOk ? 8 : 0) | (core.imuOk ? 16 : 0) | (simActive ? 32 : 0);
    r.pc_cm = isnan(core.predClosed) ? 0 : (int32_t)lroundf(core.predClosed * 100); r.po_cm = isnan(core.predOpen) ? 0 : (int32_t)lroundf(core.predOpen * 100);
    r.k_e6 = (uint16_t)constrain(lroundf(core.k * 1e6f), 0, 65535); r.temp_c10 = (int16_t)lroundf(baro.tempC * 10);
    if (core.state >= fc::PAD) flog.add(r, core.state < fc::DESCENT || (int32_t)(now - core.tApogee) < 10000);

    static bool releaseSent = false;
    if (!core.release) releaseSent = false;
    if (now - lastHb >= 50 || (core.release && !releaseSent)) { lastHb = now; releaseSent = core.release; sendHeartbeat(now); }   // release goes out at once

    Snap n;
    n.state = core.state; n.mode = core.cfg.mode; n.reason = core.reason; n.release = core.release; n.sim = simActive; n.resumed = core.resumed;
    n.baroOk = core.baroOk; n.imuOk = core.imuOk; n.h = core.h; n.v = core.v; n.a = core.a; n.hRaw = core.hRaw; n.hMax = core.hMax;
    n.predClosed = core.predClosed; n.predOpen = core.predOpen; n.k = core.k; n.kSigma = core.kSigma; n.accel = s.accel_g; n.accelPeak = core.accelPeak;
    n.tempC = baro.tempC; n.pressure = baro.pressurePa; n.sinceLiftoff = core.sinceLiftoff(now);
    auto rel = [&](uint32_t t) { return (t && core.state >= fc::BOOST) ? (int32_t)(t - core.tLiftoff) / 1000.0f : NAN; };
    n.releaseT = core.release ? rel(core.tRelease) : NAN; n.releaseH = core.releaseH; n.releaseV = core.releaseV;
    n.burnoutT = core.state >= fc::COAST ? rel(core.tBurnout) : NAN; n.apogeeT = core.state >= fc::DESCENT ? rel(core.tApogee) : NAN;
    n.landedT = core.state >= fc::LANDED ? rel(core.tLanded) : NAN; n.multMeasured = core.multMeasured; n.kAtRelease = core.kAtRelease;
    n.ground = core.ground; n.rejected = core.rejected; n.cfg = core.cfg;
    portENTER_CRITICAL(&snapMux); snap = n; portEXIT_CRITICAL(&snapMux);
  }
}

// ---------- saving the flight (loop task, only after apogee) ----------
struct Saver { bool open = false; uint32_t saved = 0, lastAt = 0; uint16_t no = 0; } saver;
String saveStatus = "no flight yet";
void saveFlightTick() {
  if (!flightStarted) return;
  Snap s = getSnap(); uint32_t now = millis();
  bool afterApogee = s.state >= fc::DESCENT && (s.apogeeT == s.apogeeT) && s.sinceLiftoff > s.apogeeT + 1.5f;
  bool timeout = s.sinceLiftoff > 60;                         // no apogee seen (pressure sensor dead): save anyway
  if (!afterApogee && !timeout) return;
  bool final = s.state == fc::LANDED || flog.n >= flog.cap || s.sinceLiftoff > 400;
  if (saver.open && !final && now - saver.lastAt < 3000) return;
  uint32_t n = flog.n;
  if (!saver.no) {
    // take the flight number now and store the next one at once, so a power cut before landing never lets the next
    // flight overwrite this one
    saver.no = flightNo; flightNo++; prefs.putUShort("flightNo", flightNo);
  }
  String path = flightPath(saver.no, "bin");
  if (!saver.open) {
    makeRoom(n * sizeof(LogRec) + 64 * 1024);
    File f = LittleFS.open(path, "w");
    if (!f) { saveStatus = "ERROR: cannot create " + path; return; }
    LogHdr h = {}; h.magic = LOG_MAGIC; h.version = 3; h.recSize = sizeof(LogRec); h.flightNo = saver.no; h.sim = s.sim;
    h.tLiftoff = tLiftoffLog; h.groundAlt = s.ground; h.cfg = s.cfg;
    f.write((uint8_t *)&h, sizeof h); f.close(); saver.open = true; saver.saved = 0;
  }
  if (n > saver.saved) {
    File f = LittleFS.open(path, "a");
    if (f) { f.write((uint8_t *)&flog.buf[saver.saved], (n - saver.saved) * sizeof(LogRec)); f.close(); saver.saved = n; }
  }
  saver.lastAt = now;
  saveStatus = "flight " + String(saver.no) + ": " + String(saver.saved) + " samples saved" + (final ? "" : " (still recording)");
  if (final) {
    File t = LittleFS.open(flightPath(saver.no, "txt"), "w");
    if (t) {
      t.printf("{\"flight\":%u,\"sim\":%s,\"mode\":\"%s\",\"apogee_ft\":%.1f,\"apogee_m\":%.2f,\"apogee_s\":%.2f,\"burnout_s\":%.2f,"
               "\"released\":%s,\"release_s\":%.2f,\"release_ft\":%.1f,\"release_fts\":%.1f,\"reason\":\"%s\",\"target_ft\":%.0f,"
               "\"timer_s\":%.2f,\"k_closed_e3\":%.3f,\"open_mult_used\":%.2f,\"open_mult_measured\":%.2f,\"peak_g\":%.1f,\"samples\":%u}",
               saver.no, s.sim ? "true" : "false", fc::modeName(s.cfg.mode), s.hMax / 0.3048f, s.hMax, s.apogeeT, s.burnoutT,
               s.release ? "true" : "false", s.releaseT, s.releaseH / 0.3048f, s.releaseV / 0.3048f, fc::reasonName(s.reason),
               s.cfg.target_m / 0.3048f, s.cfg.timer_s, s.kAtRelease == s.kAtRelease ? s.kAtRelease * 1e3 : s.k * 1e3, s.cfg.open_mult,
               s.multMeasured, s.accelPeak, (unsigned)saver.saved);
      t.close();
    }
    saveStatus = "flight " + String(saver.no) + " saved (" + String(saver.saved) + " samples)";
    Serial.println(saveStatus);
    saver = Saver(); flightStarted = false;
  }
}

// ---------- phone Wi-Fi and radio napping ----------
PadWifi padWifi;
void setPhoneWifi(bool on) {
  if (on) {
    WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SSID, AP_PASS, AB_CHANNEL, 0, 2);
    dns.stop(); dns.start(53, "*", WiFi.softAPIP());
  } else {
    WiFi.softAPdisconnect(true);             // hotspot off, STA side (servo link) stays up
    esp_wifi_set_channel(AB_CHANNEL, WIFI_SECOND_CHAN_NONE);
  }
  Serial.printf("phone Wi-Fi %s\n", on ? "ON" : "OFF (servo link stays on)");
}
// nap = listen half the time (100 of every 200 ms). Sending is not affected. Only used on the pad with the hotspot off.
void setRadioNap(bool nap) {
  esp_now_set_wake_window(nap ? 100 : 65535);
  esp_wifi_connectionless_module_set_wake_interval(nap ? 200 : ESP_WIFI_CONNECTIONLESS_INTERVAL_DEFAULT_MODE);
  esp_wifi_set_ps(nap ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
}
void wifiTick(const Snap &s) {
  static bool apOn = true, napping = false; static uint32_t pressedAt = 0;
  uint32_t now = millis();
  if (digitalRead(PIN_BOOT) == LOW) { if (!pressedAt) pressedAt = now | 1; } else pressedAt = 0;
  bool held = pressedAt && now - pressedAt >= 2000;
  bool want = padWifi.update(now, s.state, s.sim, held, s.cfg.mode != fc::MODE_LOG_ONLY, servoLinked());
  bool nap = !want && s.state == fc::PAD;
  if (nap != napping && !nap) { setRadioNap(false); napping = false; }      // fully awake first (liftoff, or before the hotspot)
  if (want != apOn) { setPhoneWifi(want); apOn = want; }
  if (nap != napping) { setRadioNap(true); napping = true; }
}

// ---------- LEDs (WS2812 through the RMT peripheral, no library) ----------
void ledsShow(uint8_t r, uint8_t g, uint8_t b) {
  static rmt_data_t bits[24 * NUM_LEDS]; static bool init = false;
  if (!init) { init = rmtInit(PIN_LED, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000); if (!init) return; }
  uint8_t c[3] = {g, r, b}; int i = 0;
  for (int l = 0; l < NUM_LEDS; l++) for (int k = 0; k < 3; k++) for (int bit = 7; bit >= 0; bit--) {
    bool one = c[k] & (1 << bit);
    bits[i].level0 = 1; bits[i].duration0 = one ? 8 : 4; bits[i].level1 = 0; bits[i].duration1 = one ? 4 : 8; i++;
  }
  rmtWrite(PIN_LED, bits, 24 * NUM_LEDS, RMT_WAIT_FOR_EVER);
}
void ledTick() {
  static uint32_t lastAt = 0; static uint32_t last = 0xFFFFFFFF; uint32_t now = millis();
  if (now - lastAt < 100) return; lastAt = now;
  Snap s = getSnap(); bool blink = (now / 500) % 2, fast = (now / 125) % 2;
  uint32_t col;
  if (!s.baroOk) col = fast ? 0x200000 : 0;                                      // red fast: pressure sensor problem
  else if (s.state == fc::SAFE) col = (s.cfg.mode != fc::MODE_LOG_ONLY && !servoLinked()) ? (blink ? 0x000020 : 0x200000) : 0x000020;   // blue (red blink: no servo)
  else if (s.state == fc::PAD) col = blink ? 0x002000 : (s.cfg.mode != fc::MODE_LOG_ONLY && !servoLinked()) ? 0x200000 : 0;   // green blink: ARMED (green/red: servo board lost)
  else if (s.state <= fc::COAST) col = s.release ? 0x200020 : 0x202020;          // white in flight, purple once released
  else if (s.state == fc::DESCENT) col = 0x200020;
  else col = blink ? 0x002020 : 0;                                               // cyan blink: landed
  static uint32_t sentAt = 0;                                                    // resend every second in case one was missed
  if (col == last && now - sentAt < 1000) return;
  last = col; sentAt = now;
  ledsShow(col >> 16, (col >> 8) & 0xFF, col & 0xFF);
}

float vbat = NAN;
void readBattery() {
  static uint32_t at = 0; if (millis() - at < 2000 && at) return; at = millis();
  digitalWrite(PIN_VBAT_EN, LOW); delayMicroseconds(200);
  uint32_t mv = 0; for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_VBAT);
  vbat = mv / 8 * 2 / 1000.0f;
}

// ---------- web ----------
float argF(const char *n, float def) { return web.hasArg(n) ? web.arg(n).toFloat() : def; }
void reply(const String &msg) { web.send(200, "text/plain", msg); }
String jsonNum(float x, int d = 1) { if (x != x) return "null"; return String(x, d); }

void handleStatus() {
  Snap s = getSnap(); uint32_t now = millis();
  ServoStat sv; portENTER_CRITICAL(&servoMux); memcpy(&sv, (const void *)&servo, sizeof sv); portEXIT_CRITICAL(&servoMux);
  String armP = s.state == fc::SAFE ? armProblem(s.cfg) : String("");
  String j; j.reserve(1400);
  j += "{\"fw\":\""; j += FW_VERSION; j += "\",\"state\":\""; j += fc::stateName(s.state); j += "\",\"stn\":"; j += s.state;
  j += ",\"mode\":"; j += s.cfg.mode; j += ",\"sim\":"; j += s.sim ? "true" : "false"; j += ",\"resumed\":"; j += s.resumed ? "true" : "false";
  j += ",\"h\":" + jsonNum(s.h / 0.3048f) + ",\"v\":" + jsonNum(s.v / 0.3048f) + ",\"hmax\":" + jsonNum(s.hMax / 0.3048f);
  j += ",\"pc\":" + jsonNum(s.predClosed / 0.3048f) + ",\"po\":" + jsonNum(s.predOpen / 0.3048f) + ",\"k\":" + jsonNum(s.k * 1e3, 3);
  j += ",\"acc\":" + jsonNum(s.accel, 2) + ",\"accpk\":" + jsonNum(s.accelPeak, 1) + ",\"temp\":" + jsonNum(s.tempC) + ",\"p\":" + jsonNum(s.pressure, 0);
  j += ",\"tl\":" + jsonNum(s.sinceLiftoff, 2) + ",\"release\":" + String(s.release ? "true" : "false") + ",\"reason\":\"" + fc::reasonName(s.reason) + "\"";
  j += ",\"relt\":" + jsonNum(s.releaseT, 2) + ",\"relh\":" + jsonNum(s.releaseH / 0.3048f) + ",\"relv\":" + jsonNum(s.releaseV / 0.3048f);
  j += ",\"burnt\":" + jsonNum(s.burnoutT, 2) + ",\"apot\":" + jsonNum(s.apogeeT, 2) + ",\"mult_meas\":" + jsonNum(s.multMeasured, 2);
  j += ",\"baro\":\"" + String(baro.name()) + "\",\"baro_ok\":" + String(s.baroOk ? "true" : "false") + ",\"imu_ok\":" + String(s.imuOk ? "true" : "false");
  j += ",\"rejected\":" + String(s.rejected) + ",\"vbat\":" + jsonNum(vbat, 2);
  j += ",\"sv_link\":" + String(sv.heard && now - sv.at < 1000 ? "true" : "false") + ",\"sv_hears\":" + String((sv.flags & 2) ? "true" : "false") + ",\"sv_age\":" + String(sv.heard ? (now - sv.at) : -1);
  j += ",\"sv_rel\":" + String(sv.released ? "true" : "false") + ",\"sv_lock\":" + String(sv.lock) + ",\"sv_relang\":" + String(sv.rel);
  j += ",\"sv_why\":" + String(sv.why) + ",\"sv_backup\":" + String((sv.flags & 1) ? "true" : "false") + ",\"sv_rssi\":" + String(sv.rssi);
  j += ",\"arm_problem\":\"" + armP + "\",\"log_n\":" + String(flog.n) + ",\"log_cap\":" + String(flog.cap) + ",\"save\":\"" + saveStatus + "\"";
  j += ",\"flight_no\":" + String(flightNo) + ",\"wifi_off_in\":" + String(padWifi.secondsLeft(now));
  j += ",\"cfg\":{\"mode\":" + String(s.cfg.mode) + ",\"timer\":" + String(s.cfg.timer_s, 2) + ",\"target_ft\":" + String(s.cfg.target_m / 0.3048f, 0);
  j += ",\"k\":" + String(s.cfg.k_closed * 1e3, 3) + ",\"mult\":" + String(s.cfg.open_mult, 2) + ",\"delay\":" + String(s.cfg.deploy_delay_s, 2);
  j += ",\"margin_ft\":" + String(s.cfg.margin_m / 0.3048f, 0) + ",\"mins\":" + String(s.cfg.min_deploy_s, 1) + ",\"minalt_ft\":" + String(s.cfg.min_deploy_alt_m / 0.3048f, 0);
  j += ",\"backup\":" + String(s.cfg.backup_s, 1) + ",\"lalt_ft\":" + String(s.cfg.launch_alt_m / 0.3048f, 0) + ",\"lv\":" + String(s.cfg.launch_vz, 1);
  j += ",\"lg\":" + String(s.cfg.launch_g, 1) + ",\"maxburn\":" + String(s.cfg.max_burn_s, 1) + "}}";
  web.send(200, "application/json", j);
}
void handleCfg() {
  Snap s = getSnap(); fc::Config c = s.cfg;
  c.mode = (uint8_t)argF("mode", c.mode); c.timer_s = argF("timer", c.timer_s); c.target_m = argF("target_ft", c.target_m / 0.3048f) * 0.3048f;
  c.k_closed = argF("k", c.k_closed * 1e3) / 1e3; c.open_mult = argF("mult", c.open_mult); c.deploy_delay_s = argF("delay", c.deploy_delay_s);
  c.margin_m = argF("margin_ft", c.margin_m / 0.3048f) * 0.3048f; c.min_deploy_s = argF("mins", c.min_deploy_s);
  c.min_deploy_alt_m = argF("minalt_ft", c.min_deploy_alt_m / 0.3048f) * 0.3048f; c.backup_s = argF("backup", c.backup_s);
  c.launch_alt_m = argF("lalt_ft", c.launch_alt_m / 0.3048f) * 0.3048f; c.launch_vz = argF("lv", c.launch_vz);
  c.launch_g = argF("lg", c.launch_g); c.max_burn_s = argF("maxburn", c.max_burn_s);
  String e = checkCfg(c); if (e.length()) { reply("not saved: " + e); return; }
  pendingCfg = c; reply(runCmd(C_CFG));
}
void servoCmd(uint8_t type, uint8_t a, uint8_t b) {
  Snap s = getSnap();
  if (!(s.state == fc::SAFE || s.state == fc::LANDED)) { reply("servo commands only in SAFE or LANDED"); return; }
  if (!servoLinked()) { reply(servoHeard() ? "servo board does not hear the Mercury" : "servo board not heard"); return; }
  gcType = type; gcA = a; gcB = b; gcId++; gcRepeat = 5; reply("sent");
}
void handleFlights() {
  String j = "["; bool first = true;
  File d = LittleFS.open("/f");
  if (d) for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String nm = f.name(); if (!nm.endsWith(".bin")) continue;
    int no = nm.toInt(); String sum = "null";
    File t = LittleFS.open(flightPath(no, "txt")); if (t) { sum = t.readString(); t.close(); }
    if (!first) j += ","; first = false;
    j += "{\"no\":" + String(no) + ",\"bytes\":" + String(f.size()) + ",\"summary\":" + (sum.length() ? sum : String("null")) + "}";
  }
  j += "]"; web.send(200, "application/json", j);
}
void handleLog() {
  int no = web.arg("n").toInt();
  File f = LittleFS.open(flightPath(no, "bin"));
  if (!f) { web.send(404, "text/plain", "no such flight"); return; }
  LogHdr h; if (f.read((uint8_t *)&h, sizeof h) != sizeof h || h.magic != LOG_MAGIC || h.recSize != sizeof(LogRec)) { web.send(500, "text/plain", "bad file"); return; }
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.sendHeader("Content-Disposition", "attachment; filename=airbrake_flight_" + String(no) + ".csv");
  web.send(200, "text/csv", "");
  char line[256];
  snprintf(line, sizeof line, "# airbrake v3 flight %u%s, mode %s, timer %.2f s, target %.0f ft, k %.3fe-3, open multiplier %.2f, delay %.2f s\n",
           h.flightNo, h.sim ? " (BENCH SIMULATION)" : "", fc::modeName(h.cfg.mode), h.cfg.timer_s, h.cfg.target_m / 0.3048f, h.cfg.k_closed * 1e3,
           h.cfg.open_mult, h.cfg.deploy_delay_s);
  web.sendContent(line); web.sendContent(LOG_CSV_HEADER);
  String chunk; chunk.reserve(4096); LogRec r;
  while (f.read((uint8_t *)&r, sizeof r) == sizeof r) {
    logCsvLine(line, sizeof line, r, h.tLiftoff); chunk += line;
    if (chunk.length() > 3800) { web.sendContent(chunk); chunk = ""; }
  }
  if (chunk.length()) web.sendContent(chunk);
  web.sendContent(""); f.close();
}
void handleDelete() {
  Snap s = getSnap();
  if (s.state >= fc::BOOST && s.state <= fc::DESCENT) { reply("not during a flight"); return; }
  int no = web.arg("n").toInt();
  bool ok = LittleFS.remove(flightPath(no, "bin")); LittleFS.remove(flightPath(no, "txt"));
  reply(ok ? "deleted" : "not found");
}
bool isPost() { if (web.method() == HTTP_POST) return true; web.send(405, "text/plain", "use POST"); return false; }

void setupWeb() {
  web.on("/", [] { web.send_P(200, "text/html", PAGE_HTML); });
  web.on("/s", handleStatus);
  web.on("/arm", [] { if (isPost()) reply(runCmd(C_ARM)); });
  web.on("/disarm", [] { if (isPost()) reply(runCmd(C_DISARM)); });
  web.on("/safe", [] { if (isPost()) reply(runCmd(C_SAFE)); });
  web.on("/sim", [] { if (isPost()) { if (web.arg("confirm") != "yes") reply("confirm needed"); else reply(runCmd(C_SIM)); } });
  web.on("/cfg", [] { if (isPost()) handleCfg(); });
  web.on("/test", [] { if (isPost()) { if (web.arg("confirm") != "yes") reply("confirm needed"); else servoCmd(AB_TEST_RELEASE, 0, 0); } });
  web.on("/relock", [] { if (isPost()) servoCmd(AB_RELOCK, 0, 0); });
  web.on("/angles", [] {
    if (!isPost()) return;
    int l = web.arg("lock").toInt(), r = web.arg("rel").toInt();
    if (l < 0 || l > 180 || r < 0 || r > 180 || abs(l - r) < 20) { reply("angles 0-180, at least 20 apart"); return; }
    servoCmd(AB_SET_ANGLES, l, r);
  });
  web.on("/flights", handleFlights);
  web.on("/log", handleLog);
  web.on("/del", [] { if (isPost()) handleDelete(); });
  // phones check these to decide whether a Wi-Fi network "works"; answering keeps them connected to a network with no internet
  web.on("/generate_204", [] { web.send(204); });
  web.on("/gen_204", [] { web.send(204); });
  web.on("/hotspot-detect.html", [] { web.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>"); });
  web.on("/connecttest.txt", [] { web.send(200, "text/plain", "Microsoft Connect Test"); });
  web.onNotFound([] { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); });
  web.begin();
}

// ---------- Serial ----------
void printStatus() {
  Snap s = getSnap();
  Serial.printf("[%s%s] mode %s | h %.1f ft v %.1f ft/s | max %.1f ft | baro %s imu %s | servo %s%s | vbat %.2f V | %s\n",
                fc::stateName(s.state), s.sim ? " SIM" : "", fc::modeName(s.cfg.mode), s.h / 0.3048f, s.v / 0.3048f, s.hMax / 0.3048f,
                s.baroOk ? "ok" : "FAIL", s.imuOk ? "ok" : "none", servoLinked() ? "linked" : "NOT HEARD", servo.released ? " RELEASED" : "",
                vbat, saveStatus.c_str());
  if (s.state >= fc::BOOST)
    Serial.printf("   t+%.2f s, pred apogee %.1f ft (if released now %.1f ft), k %.2fe-3, release %s at %.2f s, apogee %.2f s\n", s.sinceLiftoff,
                  s.predClosed / 0.3048f, s.predOpen / 0.3048f, s.k * 1e3, s.release ? fc::reasonName(s.reason) : "no", s.releaseT, s.apogeeT);
}
String serialLine;
void serialTick() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (serialLine.length() < 60) serialLine += c; continue; }
    serialLine.trim(); String l = serialLine; serialLine = "";
    if (!l.length()) continue;
    if (l == "s") printStatus();
    else if (l == "arm") Serial.println(runCmd(C_ARM));
    else if (l == "disarm") Serial.println(runCmd(C_DISARM));
    else if (l == "safe") Serial.println(runCmd(C_SAFE));
    else if (l == "simflight") Serial.println(runCmd(C_SIM));
    else Serial.println("commands: s, arm, disarm, safe, simflight (bench test, servo really moves)");
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  pinMode(PIN_SENSOR_EN, OUTPUT); digitalWrite(PIN_SENSOR_EN, HIGH);
  pinMode(PIN_VBAT_EN, OUTPUT); digitalWrite(PIN_VBAT_EN, LOW);
  pinMode(PIN_LED_EN, OUTPUT); digitalWrite(PIN_LED_EN, HIGH);
  delay(100);
  Wire.begin(PIN_SDA, PIN_SCL, 400000); Wire.setTimeOut(5);
  bool bOk = baro.begin(), iOk = imu.begin();
  prefs.begin("abfc", false);
  loadCfg(core.cfg); if (checkCfg(core.cfg).length()) core.cfg = fc::Config();
  flightNo = prefs.getUShort("flightNo", 1);
  if (!LittleFS.begin(true)) Serial.println("LittleFS FAILED (flights cannot be saved)");
  LittleFS.mkdir("/f");
  // a full reflash clears the settings but not the saved flights: never reuse a number that already has a file
  if (File d = LittleFS.open("/f")) for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    int no = String(f.name()).toInt(); if (no >= flightNo) flightNo = no + 1;
  }
  gcId = (uint16_t)esp_random();

  pinMode(PIN_BOOT, INPUT_PULLUP);
  WiFi.persistent(false);                    // Wi-Fi changes must not write to flash
  WiFi.mode(WIFI_AP_STA);                    // the servo link uses the STA side, so the phone hotspot can come and go
  WiFi.softAP(AP_SSID, AP_PASS, AB_CHANNEL, 0, 2);
  esp_wifi_set_ps(WIFI_PS_NONE);
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init FAILED");
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {}; memcpy(peer.peer_addr, BCAST, 6); peer.channel = AB_CHANNEL; peer.ifidx = WIFI_IF_STA; peer.encrypt = false;
  esp_now_add_peer(&peer);
  dns.start(53, "*", WiFi.softAPIP());
  if (!flog.begin(70000)) Serial.println("no RAM for the flight log!");   // after Wi-Fi, so Wi-Fi keeps enough memory
  setupWeb();

  // armed before a reboot (brown-out on the pad or in flight)? come back armed with the saved ground level
  if (prefs.getBool("armed", false)) {
    float g = prefs.getFloat("ground", NAN);
    if (g == g) { core.resumeArmed(millis(), g); flog.clear(); }
  }
  xTaskCreate(flightTask, "flight", 8192, nullptr, 5, nullptr);

  delay(200);
  Serial.printf("\n%s\nMAC %s (AP %s) | pressure: %s @0x%02X | accelerometer: %s | log RAM %u samples | flights saved so far: %u\n",
                FW_VERSION, WiFi.macAddress().c_str(), WiFi.softAPmacAddress().c_str(), bOk ? baro.name() : "NOT FOUND", baro.address(),
                iOk ? "LSM6DSO32 ok" : "NOT FOUND", (unsigned)flog.cap, (unsigned)(flightNo - 1));
  Serial.printf("Phone: Wi-Fi %s / %s -> http://192.168.4.1   %s\n", AP_SSID, AP_PASS, core.resumed ? "** RESUMED ARMED after a reboot **" : "");
}

void loop() {
  dns.processNextRequest();
  web.handleClient();
  serialTick();
  ledTick();
  Snap s = getSnap();
  wifiTick(s);
  // flash writes: settings and armed flag only on the ground, flight log only after apogee
  bool ascent = s.state == fc::BOOST || s.state == fc::COAST;
  if (!ascent) {
    if (wantSaveCfg) { wantSaveCfg = false; saveCfg(s.cfg); }
    if (wantSaveArmed) { wantSaveArmed = false; prefs.putFloat("ground", s.ground); prefs.putBool("armed", true); }
    if (wantClearArmed) { wantClearArmed = false; prefs.putBool("armed", false); }
    static uint32_t groundAt = 0;                       // keep the saved ground level fresh while waiting on the pad
    if (s.state == fc::PAD && !s.sim && millis() - groundAt > 300000) { groundAt = millis(); prefs.putFloat("ground", s.ground); }
    saveFlightTick();
    if (s.state <= fc::PAD || s.state == fc::LANDED) readBattery();
  }
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint > (s.state >= fc::BOOST && s.state <= fc::DESCENT ? 1000 : 5000)) { lastPrint = millis(); printStatus(); }
  delay(2);
}
