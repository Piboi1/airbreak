#include <Arduino.h>
// Airbrake servo ESP32 (XIAO ESP32-C3 or any ESP32): receives open/close commands from the altimeter over ESP-NOW
// and still works by hand: USB Serial Monitor (115200: o / c / s / 0..100) and Wi-Fi page (join "AIRBRAKE", open 192.168.4.1, press O or C).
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
const int CLOSED_DEG = 0;       // servo angle for 0 %   (fins/flaps closed)  - set to your mechanism
const int OPEN_DEG   = 66;      // servo angle for 100 % (fully open)
const bool REVERSED  = true;    // same direction as the earlier sketches
const int US_MIN = 500, US_MAX = 2400;   // servo pulse range for 0..180 deg

WebServer server(80);
volatile int pendingPct = -1;   // set by the radio callback, applied in loop()
int currentPct = 0;
uint32_t lastRxMs = 0; uint16_t lastSeq = 0; uint8_t lastState = 0; int32_t lastAlt = 0;
uint8_t senderMac[6] = {0}; bool haveSender = false;

// ---------- servo pulse (LEDC, 50 Hz, 14-bit) ----------
const int LEDC_CH = 0, LEDC_BITS = 14, LEDC_HZ = 50;
void servoBegin() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(SERVO_PIN, LEDC_HZ, LEDC_BITS);
#else
  ledcSetup(LEDC_CH, LEDC_HZ, LEDC_BITS); ledcAttachPin(SERVO_PIN, LEDC_CH);
#endif
}
void servoWriteDeg(int deg) {
  deg = constrain(deg, 0, 180); if (REVERSED) deg = 180 - deg;
  uint32_t us = US_MIN + (uint32_t)(US_MAX - US_MIN) * deg / 180;
  uint32_t duty = us * ((1UL << LEDC_BITS) - 1) / 20000UL;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(SERVO_PIN, duty);
#else
  ledcWrite(LEDC_CH, duty);
#endif
}
void setPct(int pct) {           // 0 = closed, 100 = open, straight to the target (servo top speed)
  pct = constrain(pct, 0, 100); currentPct = pct;
  servoWriteDeg(CLOSED_DEG + (OPEN_DEG - CLOSED_DEG) * pct / 100);
}

// ---------- ESP-NOW receive ----------
void handleMsg(const uint8_t *mac, const uint8_t *data, int len) {
  if (len != (int)sizeof(AbMsg)) return;
  AbMsg m; memcpy(&m, data, sizeof(m));
  if (!abValid(m)) return;
  lastRxMs = millis(); lastSeq = m.seq; lastState = m.state; lastAlt = m.alt_cm;
  memcpy(senderMac, mac, 6); haveSender = true;
  if (m.cmd == AB_CMD_OPEN) pendingPct = 100;
  else if (m.cmd == AB_CMD_CLOSE) pendingPct = 0;
  else if (m.cmd == AB_CMD_ANGLE) pendingPct = m.angle;
}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) { handleMsg(info->src_addr, data, len); }
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) { handleMsg(mac, data, len); }
#endif

void sendStatusBack() {          // tell the altimeter what the airbrake is doing (optional; the altimeter shows it on its page)
  if (!haveSender) return;
  if (!esp_now_is_peer_exist(senderMac)) {
    esp_now_peer_info_t p = {}; memcpy(p.peer_addr, senderMac, 6); p.channel = AB_CHANNEL; p.encrypt = false; esp_now_add_peer(&p);
  }
  AbMsg m = {}; m.magic = AB_MAGIC; m.key = AB_GROUP_KEY; m.version = AB_VERSION; m.cmd = AB_CMD_STATUS;
  m.angle = (uint8_t)currentPct; m.state = lastState; m.seq = lastSeq; m.check = abChecksum(m);
  esp_now_send(senderMac, (uint8_t *)&m, sizeof(m));
}

// ---------- web page ----------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta name=viewport content="width=device-width,initial-scale=1"><title>Airbrake</title>
<style>body{font-family:sans-serif;text-align:center;padding:20px;background:#111;color:#eee}button{width:100%;font-size:1.8em;padding:.8em;margin:10px 0;border:0;border-radius:12px;color:#fff}
#o{background:#c0392b}#c{background:#2980b9}#s{opacity:.85}</style></head><body><h2>Airbrake</h2><p>Keys: O open, C close</p>
<button id=o onclick="go('open')">OPEN (O)</button><button id=c onclick="go('close')">CLOSE (C)</button><p id=s>...</p>
<script>function go(p){fetch('/'+p).then(r=>r.text()).then(t=>s.textContent=t)}
document.addEventListener('keydown',e=>{if(e.repeat)return;let k=e.key.toLowerCase();if(k=='o')go('open');if(k=='c')go('close')});
setInterval(()=>fetch('/status').then(r=>r.text()).then(t=>s.textContent=t),1000);</script></body></html>)HTML";
String statusText() {
  String s = "airbrake " + String(currentPct) + "% open | altimeter link: ";
  if (lastRxMs == 0) s += "none yet"; else s += String((millis() - lastRxMs) / 1000.0, 1) + " s ago, alt " + String(lastAlt / 100.0, 1) + " m, state " + String(lastState);
  return s;
}

void setup() {
  Serial.begin(115200);
  servoBegin(); setPct(0);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("AIRBRAKE", "airbrake123", AB_CHANNEL);
  esp_wifi_set_channel(AB_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init FAILED");
  esp_now_register_recv_cb(onRecv);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/open", []() { setPct(100); server.send(200, "text/plain", statusText()); });
  server.on("/close", []() { setPct(0); server.send(200, "text/plain", statusText()); });
  server.on("/status", []() { server.send(200, "text/plain", statusText()); });
  server.begin();
  Serial.print("Airbrake receiver ready. My MAC (STA): "); Serial.println(WiFi.macAddress());
  Serial.println("Keys: o open, c close, s sweep, 0..100 = percent open. Wi-Fi AIRBRAKE / 192.168.4.1");
}

void loop() {
  server.handleClient();
  if (pendingPct >= 0) { int p = pendingPct; pendingPct = -1; if (p != currentPct) { setPct(p); Serial.println("radio -> " + String(p) + "%"); } }
  static uint32_t tStat = 0;
  if (millis() - tStat > 500) { tStat = millis(); sendStatusBack(); }
  if (Serial.available()) {
    char k = Serial.peek();
    if (isDigit(k)) { setPct(Serial.parseInt()); Serial.println(statusText()); }
    else {
      k = Serial.read();
      if (k == 'o') { setPct(100); Serial.println(statusText()); }
      else if (k == 'c') { setPct(0); Serial.println(statusText()); }
      else if (k == 's') { setPct(100); delay(500); setPct(0); Serial.println("swept"); }
    }
  }
}
