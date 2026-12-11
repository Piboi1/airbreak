#include <Arduino.h>
// Airbrake servo ESP32 (XIAO ESP32-C3 or any ESP32): holds the fin latch locked, and releases the fins ONCE when the altimeter says so.
//
// The airbrake is ONE-WAY: the servo holds a latch, and anything past about 14 deg releases the fins for good. There is no closing
// in flight and no "half open". So this board knows only two positions:
//   LOCK_DEG    - latch locked (fins held in). Used at power-up and after a deliberate "relock" on the ground.
//   RELEASE_DEG - well past the ~14 deg release point, so the release is certain.
// Once released it STAYS released (latched in software too): later HOLD messages, a lost radio link or anything else never
// moves the servo back. Only a power-cycle or typing "relock" in the Serial Monitor (ground, after putting the fins back) re-locks it.
//
// Manual control: USB Serial Monitor 115200 ("release", "relock", "s" status) and Wi-Fi page (join "AIRBRAKE", 192.168.4.1).
// No extra libraries: the servo pulse is made with the ESP32's LEDC hardware. Works with ESP32 Arduino core 2.x and 3.x.
//
// Wiring (unchanged): 1S LiPo -> switch -> boost (5.0 V) -> servo red + ESP32 5V; GND common; servo orange -> SERVO_PIN.
// XIAO ESP32-C3: SERVO_PIN 3 (pin D1). Classic ESP32 DevKit: 18.

#include <WiFi.h>
#include <WebServer.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "airbrake_link.h"

#if defined(CONFIG_IDF_TARGET_ESP32C3)
const int SERVO_PIN = 3;
#else
const int SERVO_PIN = 18;
#endif
const int LOCK_DEG    = 0;      // latch locked: fins held in. Must stay well below the ~14 deg release point.
const int RELEASE_DEG = 66;     // fins released: same full travel the earlier sketches used; anything from ~25 deg up releases with margin
const bool REVERSED   = true;   // same direction as the earlier sketches
const int US_MIN = 500, US_MAX = 2400;   // servo pulse range for 0..180 deg
static_assert(LOCK_DEG >= 0 && LOCK_DEG <= 7, "LOCK_DEG must stay well below the ~14 deg release point");
static_assert(RELEASE_DEG >= 25, "RELEASE_DEG must be well past the ~14 deg release point so the release is certain");

WebServer server(80);
volatile bool releaseRequested = false;   // set by the radio callback, acted on in loop()
volatile bool heardHold = false;          // a radio RELEASE is obeyed only after a HOLD was heard since power-up / relock, so a relock
                                          // while the altimeter is still saying RELEASE cannot snap the servo back (re-arm it first)
bool released = false;                    // the latch: false -> true only, except "relock" by hand on the ground
uint32_t lastRxMs = 0; uint16_t lastSeq = 0; uint8_t lastState = 0; int32_t lastAlt = 0;
uint8_t senderMac[6] = {0}; bool haveSender = false;
const char *STATE_NAMES[] = {"PAD", "BOOST", "COAST", "DESCENT", "LANDED", "TEST"};

// ---------- servo pulse (LEDC, 50 Hz, 14-bit) ----------
const int LEDC_CH = 0, LEDC_BITS = 14, LEDC_HZ = 50;
uint32_t dutyFor(int deg) {
  deg = constrain(deg, 0, 180); if (REVERSED) deg = 180 - deg;
  uint32_t us = US_MIN + (uint32_t)(US_MAX - US_MIN) * deg / 180;
  return us * ((1UL << LEDC_BITS) - 1) / 20000UL;
}
void servoWriteDeg(int deg) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(SERVO_PIN, dutyFor(deg));
#else
  ledcWrite(LEDC_CH, dutyFor(deg));
#endif
}
void servoBegin() {              // the very first pulse on the pin is already the LOCK position (no twitch towards release)
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(SERVO_PIN, LEDC_HZ, LEDC_BITS);
  ledcWrite(SERVO_PIN, dutyFor(LOCK_DEG));
#else
  ledcSetup(LEDC_CH, LEDC_HZ, LEDC_BITS);
  ledcWrite(LEDC_CH, dutyFor(LOCK_DEG));
  ledcAttachPin(SERVO_PIN, LEDC_CH);
#endif
}
void releaseFins(const char *why) {
  if (released) return;
  released = true; servoWriteDeg(RELEASE_DEG);
  Serial.printf("RELEASED (%s)\n", why);
}
void relock() {                  // ground only, by hand, after the fins have been put back
  released = false; releaseRequested = false; heardHold = false; servoWriteDeg(LOCK_DEG);
  Serial.println("re-locked: latch at LOCK_DEG. Re-arm the altimeter too (r, or RE-ZERO + RE-ARM on its page).");
}

// ---------- ESP-NOW receive ----------
void handleMsg(const uint8_t *mac, const uint8_t *data, int len) {
  if (len != (int)sizeof(AbMsg)) return;
  AbMsg m; memcpy(&m, data, sizeof(m));
  if (!abValid(m)) return;
  lastRxMs = millis(); lastSeq = m.seq; lastState = m.state; lastAlt = m.alt_cm;
  memcpy(senderMac, mac, 6); haveSender = true;
  if (m.cmd == AB_CMD_HOLD) heardHold = true;             // HOLD moves nothing: the latch is already locked, or released for good
  else if (m.cmd == AB_CMD_RELEASE && heardHold) releaseRequested = true;
}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) { handleMsg(info->src_addr, data, len); }
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) { handleMsg(mac, data, len); }
#endif

void sendStatusBack() {          // tell the altimeter whether the fins are released (shown on its page and logged)
  if (!haveSender) return;
  if (!esp_now_is_peer_exist(senderMac)) {
    esp_now_peer_info_t p = {}; memcpy(p.peer_addr, senderMac, 6); p.channel = AB_CHANNEL; p.encrypt = false; esp_now_add_peer(&p);
  }
  AbMsg m = {}; m.magic = AB_MAGIC; m.key = AB_GROUP_KEY; m.version = AB_VERSION; m.cmd = AB_CMD_STATUS;
  m.released = released ? 1 : 0; m.state = lastState; m.seq = lastSeq; m.check = abChecksum(m);
  esp_now_send(senderMac, (uint8_t *)&m, sizeof(m));
}

// ---------- web page ----------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width,initial-scale=1"><title>Airbrake</title>
<style>body{font-family:sans-serif;text-align:center;padding:20px;background:#111;color:#eee}button{width:100%;font-size:1.6em;padding:.8em;margin:10px 0;border:0;border-radius:12px;color:#fff;background:#c0392b}
#s{opacity:.85}</style></head><body><h2>Airbrake (one-way release)</h2>
<p>Releasing is one-way. To re-lock: put the fins back, then power-cycle this board (or type <code>relock</code> in its Serial Monitor).</p>
<button onclick="if(confirm('Release the fins now? This is one-way.'))fetch('/release').then(r=>r.text()).then(t=>s.textContent=t)">RELEASE FINS</button><p id=s>...</p>
<script>setInterval(()=>fetch('/status').then(r=>r.text()).then(t=>s.textContent=t),1000);</script></body></html>)HTML";
String statusText() {
  String s = String("fins ") + (released ? "RELEASED" : "locked") + " | altimeter link: ";
  if (lastRxMs == 0) s += "none yet";
  else s += String((millis() - lastRxMs) / 1000.0, 1) + " s ago, alt " + String(lastAlt / 100.0, 1) + " m, state " + (lastState <= 5 ? STATE_NAMES[lastState] : "?");
  return s;
}

void setup() {
  servoBegin();                  // first thing: latch locked
  Serial.begin(115200);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("AIRBRAKE", "airbrake123", AB_CHANNEL);
  esp_wifi_set_channel(AB_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init FAILED");
  esp_now_register_recv_cb(onRecv);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/release", []() { releaseFins("web page"); server.send(200, "text/plain", statusText()); });
  server.on("/status", []() { server.send(200, "text/plain", statusText()); });
  server.begin();
  Serial.print("Airbrake receiver ready, latch LOCKED. My MAC (STA): "); Serial.println(WiFi.macAddress());
  Serial.println("Type: release (one-way), relock (ground, fins back in), s status. Wi-Fi AIRBRAKE / 192.168.4.1");
}

void loop() {
  server.handleClient();
  if (releaseRequested && !released) releaseFins("radio");
  if (released) {                // keep re-sending the release pulse (cheap insurance if the servo browned out and lost position)
    static uint32_t tHold = 0; if (millis() - tHold > 1000) { tHold = millis(); servoWriteDeg(RELEASE_DEG); }
  }
  static uint32_t tStat = 0;
  if (millis() - tStat > 500) { tStat = millis(); sendStatusBack(); }
  if (Serial.available()) {
    String c = Serial.readStringUntil('\n'); c.trim();
    if (c == "release") releaseFins("Serial Monitor");
    else if (c == "relock") relock();
    Serial.println(statusText());
  }
}
