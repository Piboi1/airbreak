#include <Arduino.h>
// XIAO ESP32-C3 airbrake servo board (airbrake v3). Holds the fin latch and releases it ONCE when the Mercury says so.
//
// Release happens when ANY of these is true (and never otherwise):
//   1. the Mercury heartbeat says release=1 while it is in flight (COAST or DESCENT)
//   2. BACKUP: we heard a liftoff, the Mercury then went silent (or rebooted) and the backup time after liftoff has passed
//   3. ground test from the Mercury's phone page (only while the Mercury is SAFE or LANDED)
//   4. typing "release" in the Serial Monitor (115200)
// The servo moves FIRST; the "released" flag is written to flash afterwards (flash writes stall this chip briefly).
// After a reboot it stays released until a deliberate relock (phone page or Serial "relock"), so a brown-out in flight
// can never pull the latch back against the fins.
//
// Wiring: servo signal -> D2 (GPIO4); servo + XIAO 5V from the 5 V boost; all grounds common.
// Servo angle -> pulse: 600 us + 10 us per degree (same as the timer sketches). Locked 180, released 110 by default.
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include "ab_link.h"

const int SERVO_PIN = D2;
const int DEFAULT_LOCK = 180, DEFAULT_RELEASE = 110;
const int MIN_SEPARATION = 20;            // locked and released angles must be at least this far apart
const uint32_t LINK_LOST_MS = 400;        // no heartbeat for this long = link lost
const uint32_t FLIGHT_LATCH_MS = 120000;  // the backup timer forgets a liftoff after this long

static const uint8_t FC_MAC[6] = AB_FC_MAC;
static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

Preferences prefs;
int lockDeg = DEFAULT_LOCK, relDeg = DEFAULT_RELEASE;
bool released = false; uint8_t why = AB_WHY_NONE;
volatile bool saveNeeded = false;

// last heartbeat (written in the radio callback, copied out in loop)
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile bool newMsg = false; AbMsg rxMsg; uint32_t rxAt = 0;
uint32_t lastHbMs = 0; uint8_t fcState = AB_SAFE; bool everHeard = false;
bool flightLatched = false; uint32_t liftoffLocal = 0; uint32_t backupMs = 0;
uint16_t lastCmdId = 0; bool cmdSeen = false;
uint16_t txSeq = 0; uint32_t lastStatusMs = 0; bool statusNow = true;
uint32_t hbCount = 0;

// ---------- servo ----------
uint32_t dutyFor(int deg) { deg = constrain(deg, 0, 180); uint32_t us = 600 + 10 * deg; return us * ((1UL << 14) - 1) / 20000UL; }
void servoTo(int deg) { ledcWrite(SERVO_PIN, dutyFor(deg)); }

void doRelease(uint8_t reason) {
  if (released) return;
  servoTo(relDeg);                         // move first
  released = true; why = reason; saveNeeded = true; statusNow = true;
  Serial.printf("RELEASED (%s)\n", reason == AB_WHY_FC ? "Mercury command" : reason == AB_WHY_BACKUP ? "BACKUP timer, link lost" :
                reason == AB_WHY_TEST ? "ground test from phone" : "Serial");
}
void doRelock() {
  released = false; why = AB_WHY_NONE; servoTo(lockDeg); saveNeeded = true; statusNow = true;
  Serial.println("re-locked");
}
bool setAngles(int l, int r) {
  if (l < 0 || l > 180 || r < 0 || r > 180 || abs(l - r) < MIN_SEPARATION) return false;
  lockDeg = l; relDeg = r; servoTo(released ? relDeg : lockDeg); saveNeeded = true; statusNow = true;
  Serial.printf("angles: locked %d, released %d\n", lockDeg, relDeg);
  return true;
}
void save() {
  prefs.putUChar("lock", lockDeg); prefs.putUChar("rel", relDeg); prefs.putBool("released", released); prefs.putUChar("why", why);
}

// ---------- radio ----------
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!abValid(data, len) || !abMacMatch(info->src_addr, FC_MAC)) return;
  portENTER_CRITICAL(&mux); memcpy(&rxMsg, data, sizeof(AbMsg)); rxAt = millis(); newMsg = true; portEXIT_CRITICAL(&mux);
}
void sendStatus() {
  AbMsg m; memset(&m, 0, sizeof m);
  m.type = AB_STATUS; m.seq = ++txSeq; m.release = released; m.a = lockDeg; m.b = relDeg; m.cmd_id = lastCmdId; m.why = why;
  bool linkOk = everHeard && millis() - lastHbMs < 1000;
  m.flags = ((flightLatched && backupMs && !released) ? 1 : 0) | (linkOk ? 2 : 0) | (saveNeeded ? 0 : 4);
  m.state = fcState;
  abSeal(m);
  esp_now_send(BCAST, (uint8_t *)&m, sizeof m);
  lastStatusMs = millis(); statusNow = false;
}

void handle(const AbMsg &m, uint32_t at) {
  if (m.type == AB_HEARTBEAT) {
    lastHbMs = at; everHeard = true; fcState = m.state; hbCount++;
    if (m.state == AB_BOOST || m.state == AB_COAST) {
      // remember the liftoff time from the FIRST heartbeat that has it. If the Mercury reboots in flight it can only
      // guess a later liftoff; our own clock keeps the true one for the backup timer.
      if (m.since_liftoff_ms != 0xFFFFFFFFUL && !flightLatched) { liftoffLocal = at - m.since_liftoff_ms; flightLatched = true; }
      backupMs = m.backup_ms;
    } else if (m.state == AB_DESCENT || m.state == AB_LANDED) {
      flightLatched = false;               // normal end of the ascent: the Mercury did its job, no backup needed
    }
    if (m.release && (m.state == AB_COAST || m.state == AB_DESCENT)) doRelease(AB_WHY_FC);
    return;
  }
  // ground commands: only while the Mercury is SAFE or LANDED, each command once
  bool ground = (fcState == AB_SAFE || fcState == AB_LANDED) && at - lastHbMs < 1500 && !flightLatched;
  if (!ground || (cmdSeen && m.cmd_id == lastCmdId)) { statusNow = true; return; }
  cmdSeen = true; lastCmdId = m.cmd_id;
  if (m.type == AB_TEST_RELEASE) doRelease(AB_WHY_TEST);
  else if (m.type == AB_RELOCK) doRelock();
  else if (m.type == AB_SET_ANGLES) setAngles(m.a, m.b);
  statusNow = true;
}

void printStatus() {
  uint32_t now = millis();
  Serial.printf("[%lu s] %s (lock %d / release %d)  Mercury: %s, state %u, %lu heartbeats%s\n", (unsigned long)(now / 1000),
                released ? "RELEASED" : "LOCKED", lockDeg, relDeg,
                !everHeard ? "never heard" : (now - lastHbMs < 1000 ? "linked" : "LOST"), fcState, (unsigned long)hbCount,
                (flightLatched && backupMs && !released) ? "  [backup timer running]" : "");
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);                  // never block if no computer is listening
  prefs.begin("ab-servo", false);
  lockDeg = prefs.getUChar("lock", DEFAULT_LOCK); relDeg = prefs.getUChar("rel", DEFAULT_RELEASE);
  if (abs(lockDeg - relDeg) < MIN_SEPARATION || lockDeg > 180 || relDeg > 180) { lockDeg = DEFAULT_LOCK; relDeg = DEFAULT_RELEASE; }
  released = prefs.getBool("released", false); why = released ? prefs.getUChar("why", (uint8_t)AB_WHY_BOOT) : (uint8_t)AB_WHY_NONE;
  ledcAttach(SERVO_PIN, 50, 14);
  servoTo(released ? relDeg : lockDeg);      // the very first pulse is already the right position

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(AB_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW init FAILED");
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {}; memcpy(peer.peer_addr, BCAST, 6); peer.channel = AB_CHANNEL; peer.ifidx = WIFI_IF_STA; peer.encrypt = false;
  esp_now_add_peer(&peer);

  delay(300);
  Serial.printf("\nAirbrake servo board v3. My MAC: %s (put it in AB_SERVO_MAC). Listening on channel %d.\n", WiFi.macAddress().c_str(), AB_CHANNEL);
  Serial.println("Commands: s = status, release, relock, angles <locked> <released>");
  printStatus();
}

String line;
void loop() {
  uint32_t now = millis();
  if (newMsg) {
    AbMsg m; uint32_t at;
    portENTER_CRITICAL(&mux); memcpy(&m, &rxMsg, sizeof m); at = rxAt; newMsg = false; portEXIT_CRITICAL(&mux);
    handle(m, at);
  }
  // backup timer: we saw a liftoff, and now the Mercury is silent or has rebooted (SAFE/PAD) -> release on our own clock
  if (flightLatched && !released) {
    bool lost = now - lastHbMs > LINK_LOST_MS || fcState == AB_SAFE || fcState == AB_PAD;
    if (backupMs && lost && now - liftoffLocal >= backupMs) doRelease(AB_WHY_BACKUP);
    if (now - liftoffLocal > FLIGHT_LATCH_MS) flightLatched = false;
  }
  if (statusNow || now - lastStatusMs >= 100) sendStatus();
  if (saveNeeded) { save(); saveNeeded = false; statusNow = true; }

  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line.trim();
      if (line == "s") printStatus();
      else if (line == "release") doRelease(AB_WHY_SERIAL);
      else if (line == "relock") doRelock();
      else if (line.startsWith("angles")) { int l, r; if (sscanf(line.c_str() + 6, "%d %d", &l, &r) != 2 || !setAngles(l, r)) Serial.println("usage: angles <locked> <released>, 0-180, at least 20 apart"); }
      else if (line.length()) Serial.println("? commands: s, release, relock, angles <locked> <released>");
      line = "";
    } else if (line.length() < 40) line += c;
  }
  static uint32_t lastPrint = 0;
  if (now - lastPrint > (flightLatched ? 1000 : 5000)) { lastPrint = now; printStatus(); }
  delay(1);
}
