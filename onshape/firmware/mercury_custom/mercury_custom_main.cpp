// mercury_custom: altimeter + airbrake controller for an ESP32-family altimeter board (written for the Mercury V1, board pins in board_config.h).
//  * reads the pressure sensor (BMP280/BME280, BMP388/390 or MS5611, found automatically), height above the pad, vertical speed
//  * flight states: PAD -> BOOST (launch) -> COAST (burnout) -> DESCENT (apogee) -> LANDED
//  * airbrake = ONE-WAY fin release (the servo latch lets the fins go past ~14 deg; they cannot be pulled back, no partial opening).
//    One decision in COAST: release now or keep waiting. With the drag model in board_config.h set, it releases at the last moment
//    that still brings the apogee down to the target; without it, as soon as allowed if the rocket would overshoot.
//    Once released it stays released (latched here AND on the airbrake ESP32); it is never "closed" again by the code.
//  * sends HOLD / RELEASE 20 times a second over ESP-NOW to the airbrake ESP32 (airbrake_servo_rx), which answers locked / released
//  * logs every sample to flash (LittleFS, CSV, one file per flight); download over Wi-Fi or the Serial Monitor
//  * Wi-Fi page: join "MERCURY-AB" (password mercury123), open 192.168.4.1: live status, test release, target height, logs
//  * Serial Monitor 115200: "release" test release (ground only, one-way!), e end test, tNNN target height (m), l list logs,
//    dN dump log N, x delete all logs, r re-zero + re-arm, b bench test mode on/off (release at DBG_RELEASE_M, 2 m),
//    hN.N simulate a height in bench test mode, h alone = sensor again
// Works with ESP32 Arduino core 2.x and 3.x. No extra libraries.
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "board_config.h"
#include "baro.h"
#include "airbrake_link.h"

Baro baro; Imu imu; WebServer web(80); Preferences prefs;
float targetM = TARGET_APOGEE_M;

// ---------- flight state ----------
AbState state = AB_PAD;
float p0 = 101325, h = 0, v = 0, hMax = 0, aEst = 0;      // pad pressure, height above pad (m), vertical speed (m/s), max height, accel estimate
uint32_t tLaunch = 0, tBurnout = 0, tLast = 0, tLandCheck = 0;
uint32_t tArm = 0;                                         // launch detection allowed only LAUNCH_ARM_MS after this (boot / re-arm)
bool seeded = false;                                       // height filter starts at the first real reading (no start-up jump)
float pEma = 0, lastP = 0; int spikeCount = 0;             // smoothed pressure (for re-zeroing), last accepted pressure (spike filter)
float vbat = NAN;                                          // battery voltage
bool released = false;                                     // ONE-WAY: set once, never cleared in flight (only by r / zero / bench re-arm on the ground)
bool testRelease = false;                                  // ground test: release on command
float relH = NAN, relV = NAN, relT = NAN;                  // where the release happened (for the page / log)
float predClosed = 0, predOpen = 0;                        // predicted apogee with fins locked / with fins out (m above pad)
bool dbg = false;                                          // bench test mode (release at DBG_RELEASE_M), always off after reset
float simH = NAN;                                          // simulated height (bench test without moving): NAN = use the sensor
int rxReleased = -1; uint32_t rxMs = 0;                    // what the airbrake ESP32 reports back: -1 unknown, 0 locked, 1 released
uint16_t seq = 0; int launchCount = 0, apogeeCount = 0, releaseCount = 0;
File logF; String logName; uint32_t lastFlush = 0;
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
const char *STATE_NAMES[] = {"PAD", "BOOST", "COAST", "DESCENT", "LANDED", "TEST"};

void setDbg(bool on); void rearm();
float altOf(float p) { return 44330.0f * (1.0f - powf(p / p0, 0.190295f)); }
void led(bool on) { if (PIN_LED >= 0) digitalWrite(PIN_LED, on); }
void beep(int ms) { if (PIN_BUZZER >= 0) { digitalWrite(PIN_BUZZER, 1); delay(ms); digitalWrite(PIN_BUZZER, 0); } }

// ---------- radio ----------
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *d, int len) {
#else
void onRecv(const uint8_t *mac, const uint8_t *d, int len) {
#endif
  if (len != (int)sizeof(AbMsg)) return;
  AbMsg m; memcpy(&m, d, sizeof(m));
  if (abValid(m) && m.cmd == AB_CMD_STATUS) { rxReleased = m.released ? 1 : 0; rxMs = millis(); }
}
void radioBegin() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("MERCURY-AB", "mercury123", AB_CHANNEL);
  esp_wifi_set_channel(AB_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init FAILED"); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t p = {}; memcpy(p.peer_addr, BCAST, 6); p.channel = AB_CHANNEL; p.encrypt = false; esp_now_add_peer(&p);
}
void sendCmd() {
  AbMsg m = {}; m.magic = AB_MAGIC; m.key = AB_GROUP_KEY; m.version = AB_VERSION;
  m.cmd = (released || testRelease) ? AB_CMD_RELEASE : AB_CMD_HOLD;    // repeated 20x/s; RELEASE is latched on the receiver
  m.state = testRelease ? AB_TEST : state; m.seq = ++seq;
  m.alt_cm = (int32_t)(h * 100); m.vz_cms = (int16_t)constrain(v * 100, -32000, 32000); m.check = abChecksum(m);
  esp_now_send(BCAST, (uint8_t *)&m, sizeof(m));
}

// ---------- logging ----------
void logOpen() {
  int n = 1; while (LittleFS.exists("/flight_" + String(n) + ".csv")) n++;
  logName = "/flight_" + String(n) + ".csv"; logF = LittleFS.open(logName, "w");
  if (logF) logF.println("t_ms,state,pressure_pa,height_m,vz_ms,release_cmd,airbrake_reported_released,pred_apogee_locked_m,pred_apogee_open_m,target_m");
}
void logLine(uint32_t t) {
  if (!logF) return;
  logF.printf("%lu,%s,%.1f,%.2f,%.2f,%d,%d,%.1f,%.1f,%.0f\n", (unsigned long)(t - tLaunch), STATE_NAMES[state], baro.pressurePa, h, v,
              (int)released, rxReleased, predClosed, predOpen, targetM);
  if (t - lastFlush > 1000) { logF.flush(); lastFlush = t; }
}

// ---------- apogee prediction ----------
// Height still to climb at speed v. With quadratic drag (a = -g - k v^2, k = rho CdA / 2m): ln(1 + k v^2 / g) / 2k.
// Without the drag numbers: v^2 / 2g (no drag, so it errs high).
const bool DRAG_MODEL = (ROCKET_MASS_KG > 0 && CDA_CLOSED_M2 > 0 && CDA_OPEN_M2 > CDA_CLOSED_M2);
float climbLeft(float vz, float cda) {
  if (vz <= 0) return 0;
  if (!DRAG_MODEL) return vz * vz / (2 * 9.81f);
  float tK = constrain(baro.tempC, -40.0f, 60.0f) + 273.15f;
  float rho = baro.pressurePa / (287.05f * tK);                // air density from the sensor
  float k = rho * cda / (2 * ROCKET_MASS_KG);
  return logf(1 + k * vz * vz / 9.81f) / (2 * k);
}

// ---------- the one-way release ----------
void doRelease(uint32_t t, const char *why) {
  if (released) return;
  released = true; relH = h; relV = v; relT = (t - tLaunch) / 1000.0f;
  Serial.printf("RELEASE (%s) at %.1f m, %.1f m/s, t=%.2f s; predicted apogee locked %.1f m, fins out %.1f m\n",
                why, h, v, relT, predClosed, predOpen);
}

// ---------- flight logic, once per pressure sample ----------
void step(uint32_t t) {
  float dt = (t - tLast) / 1000.0f; tLast = t; if (dt <= 0 || dt > 0.5f) dt = 0.04f;
  // spike filter: a jump of more than 20 hPa (~170 m) in one sample is impossible; drop it (but accept after 10 in a row)
  if (lastP > 0 && fabsf(baro.pressurePa - lastP) > 2000.0f && ++spikeCount < 10) return;
  spikeCount = 0; lastP = baro.pressurePa;
  pEma = (pEma <= 0) ? baro.pressurePa : 0.9f * pEma + 0.1f * baro.pressurePa;
  float z = isnan(simH) ? altOf(baro.pressurePa) : simH;
  if (!seeded) { h = z; v = 0; aEst = 0; seeded = true; }     // start the filter AT the first reading: no false climb at start-up
  // alpha-beta filter on height
  float hp = h + v * dt, r = z - hp, vOld = v;
  h = hp + 0.30f * r; v = v + 0.06f * r / dt; aEst = 0.8f * aEst + 0.2f * (v - vOld) / dt;
  if (h > hMax) hMax = h;
  predClosed = h + climbLeft(v, CDA_CLOSED_M2); predOpen = h + climbLeft(v, CDA_OPEN_M2);
  if (dbg) {                                                   // bench test: height threshold only, releases once
    if (h >= DBG_RELEASE_M) doRelease(t, "bench test");
    logLine(t); return;
  }
  switch (state) {
    case AB_PAD:
      if (isnan(simH)) {
        if ((int32_t)(t - tArm) < LAUNCH_ARM_MS) { p0 = 0.9f * p0 + 0.1f * baro.pressurePa; h = altOf(baro.pressurePa); v = 0; }  // settling: keep zeroing
        else if (fabsf(v) < 1) p0 = 0.999f * p0 + 0.001f * baro.pressurePa;   // still: follow the weather / sensor drift slowly
      }
      if ((int32_t)(t - tArm) >= LAUNCH_ARM_MS && h > LAUNCH_ALT_M && v > LAUNCH_VZ_MS) {
        bool accelOk = !imu.ok || (imu.tHighG && millis() - imu.tHighG < LAUNCH_ACCEL_WINDOW_MS);
        if (accelOk && ++launchCount >= 3) {
          state = AB_BOOST; tLaunch = t; logOpen();
          Serial.printf("LAUNCH (%s), peak accel %.1f g\n", imu.ok ? "pressure + accelerometer" : "pressure only", imu.gPeak);
        }
        if (!accelOk) launchCount = 0;
      }
      else launchCount = 0;
      break;
    case AB_BOOST:
      if ((aEst < -12.0f && t - tLaunch > 500) || t - tLaunch > MAX_BURN_MS) { state = AB_COAST; tBurnout = t; Serial.println("BURNOUT"); }
      break;
    case AB_COAST: {
      // One decision, made once: release now, or keep waiting. Releasing later only gives a HIGHER apogee, so:
      //  - never release if the rocket would not overshoot (locked prediction <= target + margin);
      //  - with the drag model: release when the prediction with fins out has risen to the target (the last moment that still works;
      //    if it is already above the target at the first allowed moment, release at once: the closest we can get);
      //  - without it: release as soon as it is allowed.
      // 3 samples in a row are needed, so a single noisy reading cannot release the fins.
      bool allowed = (t - tBurnout > DEPLOY_DELAY_MS) && h > MIN_DEPLOY_ALT_M && v > 0;
      bool want = allowed && !released && predClosed > targetM + RELEASE_MARGIN_M && (!DRAG_MODEL || predOpen >= targetM);
      if (want) { if (++releaseCount >= 3) doRelease(t, DRAG_MODEL ? "flight, drag model" : "flight, simple rule"); }
      else releaseCount = 0;
      if (v < -1.0f || h < hMax - 5) { if (++apogeeCount >= 3) { state = AB_DESCENT; Serial.printf("APOGEE %.1f m (fins %s)\n", hMax, released ? "released" : "never released"); } }
      else apogeeCount = 0;
      break; }
    case AB_DESCENT:                                           // nothing to do for the airbrake: released stays released
      if (fabsf(v) < 1.0f && h < 30) { if (!tLandCheck) tLandCheck = t; if (t - tLandCheck > 5000) { state = AB_LANDED; if (logF) logF.close(); Serial.println("LANDED"); } }
      else tLandCheck = 0;
      break;
    default: break;
  }
  if (state != AB_PAD && state != AB_LANDED) logLine(t);
}

// ---------- web page ----------
String statusJson() {
  char b[640];
  const char *cmd = released ? "RELEASE" : (testRelease ? "RELEASE (ground test)" : "HOLD");
  const char *ab = rxReleased < 0 ? "no reply yet" : (rxReleased ? "RELEASED" : "locked");
  snprintf(b, sizeof(b), "{\"mode\":\"%s\",\"state\":\"%s\",\"h\":%.1f,\"v\":%.1f,\"hmax\":%.1f,\"p\":%.0f,\"t\":%.1f,\"sensor\":\"%s\",\"command\":\"%s\",\"airbrake\":\"%s\",\"link_s\":%.1f,\"target\":%.0f,\"pred_locked\":%.1f,\"pred_open\":%.1f,\"drag_model\":%s,\"release_h\":%.1f,\"release_v\":%.1f,\"vbat\":%.2f,\"imu\":%s,\"accel_g\":%.2f,\"armed_in_s\":%.1f}",
           dbg ? (isnan(simH) ? "BENCH TEST" : "BENCH TEST (simulated height)") : "FLIGHT", STATE_NAMES[state], h, v, hMax, baro.pressurePa, baro.tempC, baro.name(), cmd, ab,
           rxMs ? (millis() - rxMs) / 1000.0 : -1.0, targetM, predClosed, predOpen, DRAG_MODEL ? "true" : "false",
           isnan(relH) ? -1.0f : relH, isnan(relV) ? 0.0f : relV, isnan(vbat) ? 0.0f : vbat, imu.ok ? "true" : "false", imu.g,
           (state == AB_PAD && (int32_t)(millis() - tArm) < LAUNCH_ARM_MS) ? (LAUNCH_ARM_MS - (millis() - tArm)) / 1000.0f : 0.0f);
  return String(b);
}
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width,initial-scale=1"><title>Mercury AB</title>
<style>body{font-family:sans-serif;padding:16px;background:#111;color:#eee}button{font-size:1.2em;padding:.6em 1em;margin:4px;border:0;border-radius:8px}pre{background:#222;padding:8px}</style></head>
<body><h2>Mercury + airbrake</h2><pre id=s>...</pre>
<p>The fins are released ONCE and cannot be pulled back. To re-arm after a test: put the fins back, re-lock the airbrake
(power-cycle its ESP32 or type <code>relock</code> in its Serial Monitor), then press RE-ZERO + RE-ARM here.</p>
<b>Bench test:</b> <button onclick="f('/dbg?on=1')">BENCH TEST ON (releases at 2 m)</button><button onclick="f('/dbg?on=0')">BENCH TEST OFF</button><br>
Simulate height (m): <input id=sh size=4><button onclick="f('/sim?h='+sh.value)">SET</button><button onclick="f('/sim?h=off')">USE SENSOR</button><br>
<button onclick="if(confirm('Release the fins now? This is one-way.'))f('/test?release=1')">TEST RELEASE (one-way)</button><button onclick="f('/test?release=0')">END TEST</button><br>
Target apogee (m): <input id=tg size=5><button onclick="f('/target?m='+tg.value)">SET</button> <button onclick="f('/zero')">RE-ZERO + RE-ARM</button>
<h3>Flight logs</h3><div id=l></div>
<script>function f(u){fetch(u).then(r=>r.text()).then(t=>{s.textContent=t;logs()})}
function logs(){fetch('/logs').then(r=>r.text()).then(t=>l.innerHTML=t)}
setInterval(()=>fetch('/status').then(r=>r.json()).then(j=>s.textContent=JSON.stringify(j,null,1)),500);logs();</script></body></html>)HTML";
void webBegin() {
  web.on("/", []() { web.send_P(200, "text/html", PAGE); });
  web.on("/status", []() { web.send(200, "application/json", statusJson()); });
  web.on("/test", []() {      // ground tests only: refused in flight
    if (state != AB_PAD && state != AB_LANDED) { web.send(403, "text/plain", "refused: in flight"); return; }
    testRelease = (web.arg("release") == "1"); web.send(200, "text/plain", statusJson()); });
  web.on("/target", []() { float m = web.arg("m").toFloat(); if (m > 20 && m < 5000 && state == AB_PAD) { targetM = m; prefs.putFloat("target", m); } web.send(200, "text/plain", statusJson()); });
  web.on("/dbg", []() { if (state == AB_PAD || state == AB_LANDED) setDbg(web.arg("on") == "1"); web.send(200, "text/plain", statusJson()); });
  web.on("/sim", []() { if (dbg) simH = (web.arg("h") == "off") ? NAN : web.arg("h").toFloat(); web.send(200, "text/plain", statusJson()); });
  web.on("/zero", []() { if (state == AB_PAD || state == AB_LANDED) rearm(); web.send(200, "text/plain", statusJson()); });
  web.on("/logs", []() {
    String s; File d = LittleFS.open("/"); File f = d.openNextFile();
    while (f) { String n = f.name(); if (!n.startsWith("/")) n = "/" + n; s += "<a href='/dl?f=" + n + "'>" + n + "</a> (" + String(f.size()) + " B)<br>"; f = d.openNextFile(); }
    web.send(200, "text/html", s.length() ? s : "no logs yet"); });
  web.on("/dl", []() { File f = LittleFS.open(web.arg("f"), "r"); if (!f) { web.send(404, "text/plain", "no such file"); return; } web.streamFile(f, "text/csv"); f.close(); });
  web.begin();
}

// ---------- re-arm (ground only): re-zero the height and clear the release ----------
// Only clears the Mercury's own decision. The airbrake ESP32 stays released until it is re-locked there (power-cycle or "relock").
void rearm() {
  p0 = (pEma > 0) ? pEma : baro.pressurePa;                 // smoothed pressure, not one noisy sample
  h = v = hMax = 0; seeded = false; tArm = millis(); imu.gPeak = 0;
  state = AB_PAD; released = false; testRelease = false;
  relH = relV = relT = NAN; releaseCount = launchCount = apogeeCount = 0;
}

// ---------- bench test mode ----------
void setDbg(bool on) {
  if (on == dbg) return;
  dbg = on; simH = NAN; testRelease = false;
  if (on) { rearm(); tArm = millis() - LAUNCH_ARM_MS; tLaunch = millis(); logOpen(); Serial.println("BENCH TEST ON: releases the fins once at " + String(DBG_RELEASE_M) + " m"); }
  else { if (logF) logF.close(); rearm(); Serial.println("BENCH TEST OFF (re-armed; re-lock the airbrake if it released)"); }
}

// ---------- serial commands ----------
void serialCmd() {
  if (!Serial.available()) return;
  String c = Serial.readStringUntil('\n'); c.trim(); if (!c.length()) return;
  bool ground = (state == AB_PAD || state == AB_LANDED);
  if (c == "release" && ground) testRelease = true;           // whole word on purpose: one-way
  else if (c == "e") testRelease = false;
  else if (c == "b" && ground) setDbg(!dbg);
  else if (c[0] == 'h' && dbg) simH = (c == "h") ? NAN : c.substring(1).toFloat();
  else if (c[0] == 't' && ground) { float m = c.substring(1).toFloat(); if (m > 20) { targetM = m; prefs.putFloat("target", m); } }
  else if (c == "r" && ground) rearm();
  else if (c == "l") { File d = LittleFS.open("/"); File f = d.openNextFile(); while (f) { Serial.printf("%s %u B\n", f.name(), (unsigned)f.size()); f = d.openNextFile(); } }
  else if (c[0] == 'd') { File f = LittleFS.open("/flight_" + c.substring(1) + ".csv", "r"); while (f && f.available()) Serial.write(f.read()); if (f) f.close(); }
  else if (c == "x" && ground) { File d = LittleFS.open("/"); File f = d.openNextFile(); while (f) { String n = String("/") + f.name(); f = d.openNextFile(); LittleFS.remove(n); } }
  Serial.println(statusJson());
}

void setup() {
  Serial.begin(115200); delay(500);
  if (PIN_LED >= 0) pinMode(PIN_LED, OUTPUT);
  if (PIN_BUZZER >= 0) pinMode(PIN_BUZZER, OUTPUT);
  prefs.begin("mercury_ab", false); targetM = prefs.getFloat("target", TARGET_APOGEE_M);
  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");
  if (PIN_VBAT_GND >= 0) { pinMode(PIN_VBAT_GND, OUTPUT); digitalWrite(PIN_VBAT_GND, LOW); }
  if (PIN_SENSOR_EN >= 0) { pinMode(PIN_SENSOR_EN, OUTPUT); digitalWrite(PIN_SENSOR_EN, HIGH); delay(100); }   // power the sensors
  bool ok = false;
  if (PIN_SDA >= 0 && PIN_SCL >= 0) { Wire.begin(PIN_SDA, PIN_SCL, 400000); ok = baro.begin(BARO_ADDR); }
  Serial.printf("pressure sensor: %s at 0x%02X %s\n", baro.name(), baro.addr, ok ? "OK" : "NOT FOUND - check PIN_SENSOR_EN / PIN_SDA / PIN_SCL in board_config.h");
  Serial.printf("accelerometer (launch confirmation): %s\n", imu.begin(IMU_ADDR) ? "LSM6DSO32 OK" : "not found - launch from pressure alone");
  // pad reference: let the sensor settle, then wait until two 1-second averages agree within 0.25 hPa (~2 m), max 15 s
  if (ok) {
    uint32_t t0 = millis(); while (millis() - t0 < 1500) baro.update();          // discard the first 1.5 s (filter settling)
    float prev = NAN;
    while (millis() - t0 < 15000) {
      float s = 0; int n = 0; uint32_t t1 = millis();
      while (millis() - t1 < 1000) if (baro.update()) { s += baro.pressurePa; n++; }
      if (!n) continue;
      float avg = s / n;
      if (!isnan(prev) && fabsf(avg - prev) < 25.0f) { p0 = avg; break; }
      prev = avg; p0 = avg;
    }
    pEma = lastP = p0;
    Serial.printf("pad pressure %.1f Pa (settled after %.1f s)\n", p0, (millis() - t0) / 1000.0f);
  }
  radioBegin(); webBegin();
  tLast = millis(); tArm = millis(); seeded = false;
  Serial.printf("ready. target apogee %.0f m, release rule: %s. Wi-Fi MERCURY-AB / 192.168.4.1\n", targetM,
                DRAG_MODEL ? "drag model (last moment that reaches the target)" : "simple (release as soon as allowed if overshooting)");
  beep(ok ? 80 : 600);
}

void loop() {
  uint32_t t = millis();
  imu.update(LAUNCH_ACCEL_G);
  if (baro.type != Baro::NONE && baro.update()) step(t);
  static uint32_t tBat = 0;
  if (PIN_VBAT_ADC >= 0 && t - tBat > 1000) { tBat = t; vbat = analogReadMilliVolts(PIN_VBAT_ADC) * 2 / 1000.0f; }
  static uint32_t tTx = 0; if (t - tTx >= 50) { tTx = t; sendCmd(); }           // 20 Hz to the airbrake
  static uint32_t tBlink = 0; if (t - tBlink > (state == AB_PAD ? 2000u : 250u)) { tBlink = t; led(true); } else if (t - tBlink > 60) led(false);
  web.handleClient();
  serialCmd();
}
