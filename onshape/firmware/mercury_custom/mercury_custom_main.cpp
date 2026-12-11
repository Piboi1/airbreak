// mercury_custom: altimeter + airbrake controller for an ESP32-family altimeter board (written for the Mercury V1, board pins in board_config.h).
//  * reads the pressure sensor (BMP280/BME280, BMP388/390 or MS5611, found automatically), height above the pad, vertical speed
//  * flight states: PAD -> BOOST (launch) -> COAST (burnout) -> DESCENT (apogee) -> LANDED
//  * airbrake control in COAST: open while the predicted apogee (h + v^2/2g, no drag: errs high) is above the target, close below it
//  * sends the airbrake command 20 times a second over ESP-NOW to the airbrake ESP32 (airbrake_servo_rx), which answers with its position
//  * logs every sample to flash (LittleFS, CSV, one file per flight); download over Wi-Fi or the Serial Monitor
//  * Wi-Fi page: join "MERCURY-AB" (password mercury123), open 192.168.4.1: live status, test open/close, target height, logs
//  * Serial Monitor 115200: o / c test, tNNN target height (m), l list logs, dN dump log N, x delete all logs, r reset pad altitude,
//    b bench test mode on/off (airbrake opens at DBG_OPEN_M, 2 m), hN.N simulate a height in bench test mode, h alone = sensor again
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

Baro baro; WebServer web(80); Preferences prefs;
float targetM = TARGET_APOGEE_M;

// ---------- flight state ----------
AbState state = AB_PAD;
float p0 = 101325, h = 0, v = 0, hMax = 0, aEst = 0;      // pad pressure, height above pad (m), vertical speed (m/s), max height, accel estimate
uint32_t tLaunch = 0, tBurnout = 0, tLast = 0, tLandCheck = 0;
int brakePct = 0, testPct = -1;                           // commanded airbrake %, ground test override
bool dbg = false;                                          // bench test mode (open at DBG_OPEN_M), always off after reset
float simH = NAN;                                          // simulated height (bench test without moving): NAN = use the sensor
int rxAngle = -1; uint32_t rxMs = 0;                       // what the airbrake ESP32 reports back
uint16_t seq = 0; int launchCount = 0, apogeeCount = 0;
File logF; String logName; uint32_t lastFlush = 0;
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
const char *STATE_NAMES[] = {"PAD", "BOOST", "COAST", "DESCENT", "LANDED", "TEST"};

void setDbg(bool on);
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
  if (abValid(m) && m.cmd == AB_CMD_STATUS) { rxAngle = m.angle; rxMs = millis(); }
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
  int pct = (testPct >= 0) ? testPct : brakePct;
  m.cmd = AB_CMD_ANGLE; m.angle = (uint8_t)pct; m.state = (testPct >= 0) ? AB_TEST : state; m.seq = ++seq;
  m.alt_cm = (int32_t)(h * 100); m.vz_cms = (int16_t)constrain(v * 100, -32000, 32000); m.check = abChecksum(m);
  esp_now_send(BCAST, (uint8_t *)&m, sizeof(m));
}

// ---------- logging ----------
void logOpen() {
  int n = 1; while (LittleFS.exists("/flight_" + String(n) + ".csv")) n++;
  logName = "/flight_" + String(n) + ".csv"; logF = LittleFS.open(logName, "w");
  if (logF) logF.println("t_ms,state,pressure_pa,height_m,vz_ms,brake_pct,airbrake_reported_pct,target_m");
}
void logLine(uint32_t t) {
  if (!logF) return;
  logF.printf("%lu,%s,%.1f,%.2f,%.2f,%d,%d,%.0f\n", (unsigned long)(t - tLaunch), STATE_NAMES[state], baro.pressurePa, h, v, brakePct, rxAngle, targetM);
  if (t - lastFlush > 1000) { logF.flush(); lastFlush = t; }
}

// ---------- flight logic, once per pressure sample ----------
void step(uint32_t t) {
  float dt = (t - tLast) / 1000.0f; tLast = t; if (dt <= 0 || dt > 0.5f) dt = 0.04f;
  float z = isnan(simH) ? altOf(baro.pressurePa) : simH;
  // alpha-beta filter on height
  float hp = h + v * dt, r = z - hp, vOld = v;
  h = hp + 0.30f * r; v = v + 0.06f * r / dt; aEst = 0.8f * aEst + 0.2f * (v - vOld) / dt;
  if (h > hMax) hMax = h;
  if (dbg) {                                                   // bench test: height threshold only
    if (h >= DBG_OPEN_M) brakePct = 100; else if (h <= DBG_CLOSE_M) brakePct = 0;
    logLine(t); return;
  }
  switch (state) {
    case AB_PAD:
      if (h < 3 && fabsf(v) < 1 && isnan(simH)) p0 = 0.999f * p0 + 0.001f * baro.pressurePa;        // follow the weather slowly while waiting
      if (h > LAUNCH_ALT_M && v > LAUNCH_VZ_MS) { if (++launchCount >= 3) { state = AB_BOOST; tLaunch = t; logOpen(); Serial.println("LAUNCH"); } }
      else launchCount = 0;
      break;
    case AB_BOOST:
      if ((aEst < -12.0f && t - tLaunch > 500) || t - tLaunch > MAX_BURN_MS) { state = AB_COAST; tBurnout = t; Serial.println("BURNOUT"); }
      break;
    case AB_COAST: {
      float pred = h + (v > 0 ? v * v / (2 * 9.81f) : 0);
      bool allowed = (t - tBurnout > DEPLOY_DELAY_MS) && h > MIN_DEPLOY_ALT_M;
      if (!allowed) brakePct = 0;
      else if (pred > targetM + BRAKE_HYST_M) brakePct = 100;
      else if (pred < targetM) brakePct = 0;
      if (v < -1.0f || h < hMax - 5) { if (++apogeeCount >= 3) { state = AB_DESCENT; brakePct = 0; Serial.printf("APOGEE %.1f m\n", hMax); } }
      else apogeeCount = 0;
      break; }
    case AB_DESCENT:
      brakePct = 0;
      if (fabsf(v) < 1.0f && h < 30) { if (!tLandCheck) tLandCheck = t; if (t - tLandCheck > 5000) { state = AB_LANDED; if (logF) logF.close(); Serial.println("LANDED"); } }
      else tLandCheck = 0;
      break;
    default: brakePct = 0; break;
  }
  if (state != AB_PAD && state != AB_LANDED) logLine(t);
}

// ---------- web page ----------
String statusJson() {
  char b[360];
  snprintf(b, sizeof(b), "{\"mode\":\"%s\",\"state\":\"%s\",\"h\":%.1f,\"v\":%.1f,\"hmax\":%.1f,\"p\":%.0f,\"t\":%.1f,\"sensor\":\"%s\",\"brake\":%d,\"airbrake\":%d,\"link_s\":%.1f,\"target\":%.0f}",
           dbg ? (isnan(simH) ? "BENCH TEST" : "BENCH TEST (simulated height)") : "FLIGHT", STATE_NAMES[state], h, v, hMax, baro.pressurePa, baro.tempC, baro.name(), testPct >= 0 ? testPct : brakePct, rxAngle,
           rxMs ? (millis() - rxMs) / 1000.0 : -1.0, targetM);
  return String(b);
}
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width,initial-scale=1"><title>Mercury AB</title>
<style>body{font-family:sans-serif;padding:16px;background:#111;color:#eee}button{font-size:1.2em;padding:.6em 1em;margin:4px;border:0;border-radius:8px}pre{background:#222;padding:8px}</style></head>
<body><h2>Mercury + airbrake</h2><pre id=s>...</pre>
<b>Bench test:</b> <button onclick="f('/dbg?on=1')">BENCH TEST ON (opens at 2 m)</button><button onclick="f('/dbg?on=0')">BENCH TEST OFF</button><br>
Simulate height (m): <input id=sh size=4><button onclick="f('/sim?h='+sh.value)">SET</button><button onclick="f('/sim?h=off')">USE SENSOR</button><br>
<button onclick="f('/test?pct=100')">TEST OPEN</button><button onclick="f('/test?pct=0')">TEST CLOSE</button><button onclick="f('/test?pct=-1')">END TEST</button><br>
Target apogee (m): <input id=tg size=5><button onclick="f('/target?m='+tg.value)">SET</button> <button onclick="f('/zero')">ZERO PAD ALTITUDE</button>
<h3>Flight logs</h3><div id=l></div>
<script>function f(u){fetch(u).then(r=>r.text()).then(t=>{s.textContent=t;logs()})}
function logs(){fetch('/logs').then(r=>r.text()).then(t=>l.innerHTML=t)}
setInterval(()=>fetch('/status').then(r=>r.json()).then(j=>s.textContent=JSON.stringify(j,null,1)),500);logs();</script></body></html>)HTML";
void webBegin() {
  web.on("/", []() { web.send_P(200, "text/html", PAGE); });
  web.on("/status", []() { web.send(200, "application/json", statusJson()); });
  web.on("/test", []() {      // ground tests only: refused in flight
    if (state != AB_PAD && state != AB_LANDED) { web.send(403, "text/plain", "refused: in flight"); return; }
    testPct = web.arg("pct").toInt(); if (testPct > 100) testPct = 100; web.send(200, "text/plain", statusJson()); });
  web.on("/target", []() { float m = web.arg("m").toFloat(); if (m > 20 && m < 5000 && state == AB_PAD) { targetM = m; prefs.putFloat("target", m); } web.send(200, "text/plain", statusJson()); });
  web.on("/dbg", []() { if (state == AB_PAD || state == AB_LANDED) setDbg(web.arg("on") == "1"); web.send(200, "text/plain", statusJson()); });
  web.on("/sim", []() { if (dbg) simH = (web.arg("h") == "off") ? NAN : web.arg("h").toFloat(); web.send(200, "text/plain", statusJson()); });
  web.on("/zero", []() { if (state == AB_PAD || state == AB_LANDED) { p0 = baro.pressurePa; h = v = hMax = 0; state = AB_PAD; } web.send(200, "text/plain", statusJson()); });
  web.on("/logs", []() {
    String s; File d = LittleFS.open("/"); File f = d.openNextFile();
    while (f) { String n = f.name(); if (!n.startsWith("/")) n = "/" + n; s += "<a href='/dl?f=" + n + "'>" + n + "</a> (" + String(f.size()) + " B)<br>"; f = d.openNextFile(); }
    web.send(200, "text/html", s.length() ? s : "no logs yet"); });
  web.on("/dl", []() { File f = LittleFS.open(web.arg("f"), "r"); if (!f) { web.send(404, "text/plain", "no such file"); return; } web.streamFile(f, "text/csv"); f.close(); });
  web.begin();
}

// ---------- bench test mode ----------
void setDbg(bool on) {
  if (on == dbg) return;
  dbg = on; simH = NAN; brakePct = 0; testPct = -1;
  if (on) { p0 = baro.pressurePa; h = v = hMax = 0; tLaunch = millis(); logOpen(); Serial.println("BENCH TEST ON: opens at " + String(DBG_OPEN_M) + " m, closes below " + String(DBG_CLOSE_M) + " m"); }
  else { if (logF) logF.close(); state = AB_PAD; Serial.println("BENCH TEST OFF"); }
}

// ---------- serial commands ----------
void serialCmd() {
  if (!Serial.available()) return;
  String c = Serial.readStringUntil('\n'); c.trim(); if (!c.length()) return;
  bool ground = (state == AB_PAD || state == AB_LANDED);
  if (c == "o" && ground) testPct = 100;
  else if (c == "c" && ground) testPct = 0;
  else if (c == "e") testPct = -1;
  else if (c == "b" && ground) setDbg(!dbg);
  else if (c[0] == 'h' && dbg) simH = (c == "h") ? NAN : c.substring(1).toFloat();
  else if (c[0] == 't' && ground) { float m = c.substring(1).toFloat(); if (m > 20) { targetM = m; prefs.putFloat("target", m); } }
  else if (c == "r" && ground) { p0 = baro.pressurePa; h = v = hMax = 0; state = AB_PAD; }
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
  bool ok = false;
  if (PIN_SDA >= 0 && PIN_SCL >= 0) { Wire.begin(PIN_SDA, PIN_SCL, 400000); ok = baro.begin(BARO_ADDR); }
  Serial.printf("pressure sensor: %s %s\n", baro.name(), ok ? "OK" : "NOT FOUND - set PIN_SDA/PIN_SCL in board_config.h (run mercury_probe)");
  // pad reference: average 50 samples
  if (ok) { float s = 0; int n = 0; uint32_t t0 = millis(); while (n < 50 && millis() - t0 < 5000) { if (baro.update()) { s += baro.pressurePa; n++; } } if (n) p0 = s / n; }
  radioBegin(); webBegin();
  tLast = millis();
  Serial.printf("ready. target apogee %.0f m. Wi-Fi MERCURY-AB / 192.168.4.1\n", targetM);
  beep(ok ? 80 : 600);
}

void loop() {
  uint32_t t = millis();
  if (baro.type != Baro::NONE && baro.update()) step(t);
  static uint32_t tTx = 0; if (t - tTx >= 50) { tTx = t; sendCmd(); }           // 20 Hz to the airbrake
  static uint32_t tBlink = 0; if (t - tBlink > (state == AB_PAD ? 2000u : 250u)) { tBlink = t; led(true); } else if (t - tBlink > 60) led(false);
  web.handleClient();
  serialCmd();
}
