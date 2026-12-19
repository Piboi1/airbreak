// Airbrake countdown timer for the Seeed XIAO ESP32-C3 that drives the servo.
//
// The XIAO makes its own Wi-Fi network. Join it with a phone, open
// http://192.168.4.1, choose a time and press Arm. The countdown runs on the
// XIAO itself, so the phone can disconnect or walk out of range: when the time
// is up the servo moves to the released angle. It never moves back on its own.
//
// Wiring: servo signal -> D2 (GPIO4), servo +5 V -> 5V, servo GND -> GND.
// Put a 100-470 uF capacitor across the servo power wires.

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include <atomic>
#include <cmath>

#include "page.h"

namespace {

// ---------------- Settings you may change ----------------
constexpr char kSsid[] = "AIRBRAKE-TIMER";
constexpr char kPassword[] = "airbrake123";  // At least 8 characters.
constexpr uint8_t kLockedDefault = 180;      // Fins held.
constexpr uint8_t kReleasedDefault = 110;    // Fins let go.
constexpr uint8_t kMinSeparation = 20;       // Locked and released angles must differ by this much.
constexpr float kMinSeconds = 1;
constexpr float kMaxSeconds = 900;
// ----------------------------------------------------------

constexpr uint8_t kServoPin = D2;  // GPIO4 on the XIAO ESP32-C3.

enum State : uint8_t { kLocked, kArmed, kReleased, kFault };
const char* const kStateNames[] = {"locked", "armed", "released", "fault"};

WebServer web(80);
DNSServer dns;
Preferences prefs;
bool prefsOk = false;

// Shared between the web code (loop task) and the release task.
std::atomic<uint8_t> state{kFault};
std::atomic<uint8_t> lockedAngle{kLockedDefault};
std::atomic<uint8_t> releasedAngle{kReleasedDefault};
std::atomic<uint32_t> armedAt{0};
std::atomic<uint32_t> durationMs{0};
std::atomic<uint32_t> releasedAt{0};
std::atomic<bool> saveNeeded{false};

// 50 Hz, 14-bit. 0 deg = 600 us, 180 deg = 2400 us (same mapping as Final 1).
bool moveServo(uint8_t angle) {
  const uint32_t pulseUs = 600 + uint32_t(angle) * 10;
  return ledcWrite(kServoPin, (pulseUs * 16383 + 10000) / 20000);
}

void saveState() {
  if (!prefsOk) return;
  const uint32_t value = uint32_t(lockedAngle.load()) | (uint32_t(releasedAngle.load()) << 8) |
                         (uint32_t(state.load() == kReleased) << 16);
  prefs.putUInt("servo", value);
}

// Call only after the state has been changed to kReleased.
// The servo moves first; saving to flash happens later in loop(), so a slow
// or failed flash write can never delay or block the release.
void releaseServo() {
  releasedAt = millis();
  if (!moveServo(releasedAngle)) state = kFault;
  saveNeeded = true;
}

// Higher priority than loop(), so a slow web request cannot delay the release.
void releaseTask(void*) {
  for (;;) {
    if (state.load() == kArmed && millis() - armedAt.load() >= durationMs.load()) {
      uint8_t expected = kArmed;
      if (state.compare_exchange_strong(expected, kReleased)) {
        releaseServo();
        Serial.println("Timer finished: RELEASED");
      }
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void sendStatus() {
  const uint32_t now = millis();
  const uint8_t s = state.load();
  uint32_t remaining = 0;
  if (s == kArmed) {
    const uint32_t elapsed = now - armedAt.load();
    const uint32_t total = durationMs.load();
    remaining = elapsed >= total ? 0 : total - elapsed;
  }
  const uint32_t rel = releasedAt.load();
  char json[220];
  snprintf(json, sizeof(json),
           "{\"state\":\"%s\",\"remaining\":%lu,\"duration\":%lu,\"locked\":%u,\"released\":%u,"
           "\"sinceRelease\":%lu,\"saved\":%s}",
           kStateNames[s], (unsigned long)remaining, (unsigned long)durationMs.load(),
           unsigned(lockedAngle.load()), unsigned(releasedAngle.load()),
           (unsigned long)(s == kReleased && rel ? now - rel : 0), prefsOk ? "true" : "false");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", json);
}

void reject(int code, const char* message) {
  web.sendHeader("Cache-Control", "no-store");
  web.send(code, "text/plain", message);
}

bool readAngle(const char* name, uint8_t& out) {
  if (!web.hasArg(name)) return false;
  const String text = web.arg(name);
  if (text.isEmpty() || text.length() > 3) return false;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
  }
  const long value = text.toInt();
  if (value < 0 || value > 180) return false;
  out = uint8_t(value);
  return true;
}

void handleArm() {
  if (state.load() != kLocked) return reject(409, "Arming needs the servo LOCKED and no timer running.");
  const float seconds = web.hasArg("seconds") ? web.arg("seconds").toFloat() : NAN;
  if (!(seconds >= kMinSeconds && seconds <= kMaxSeconds)) {
    return reject(400, "Choose a time from 1 to 900 seconds.");
  }
  durationMs = uint32_t(lroundf(seconds * 1000));
  armedAt = millis();
  state = kArmed;  // Only this task changes LOCKED, so this cannot race the release task.
  moveServo(lockedAngle);
  Serial.printf("ARMED: %.1f s\n", seconds);
  sendStatus();
}

void handleCancel() {
  uint8_t expected = kArmed;
  if (!state.compare_exchange_strong(expected, kLocked)) {
    return reject(409, expected == kReleased ? "Too late: the servo has already released."
                                             : "No timer is running.");
  }
  Serial.println("Timer cancelled");
  sendStatus();
}

void handleTestRelease() {
  if (web.arg("confirm") != "yes") return reject(400, "Confirmation missing.");
  if (state.load() != kLocked) return reject(409, "Test release needs the servo LOCKED and no timer running.");
  state = kReleased;
  releaseServo();
  Serial.println("Test release");
  sendStatus();
}

void handleRelock() {
  const uint8_t s = state.load();
  if (s != kReleased && s != kFault) return reject(409, "Relock is only for a released servo.");
  if (!moveServo(lockedAngle)) return reject(500, "Servo output failed.");
  state = kLocked;
  saveNeeded = true;
  Serial.println("Relocked");
  sendStatus();
}

void handleAngles() {
  if (state.load() != kLocked) return reject(409, "Change angles only while LOCKED and no timer is running.");
  uint8_t locked, released;
  if (!readAngle("locked", locked) || !readAngle("released", released)) {
    return reject(400, "Use whole angles from 0 to 180.");
  }
  if (abs(int(locked) - int(released)) < kMinSeparation) {
    return reject(400, "Locked and released angles must be at least 20 degrees apart.");
  }
  lockedAngle = locked;
  releasedAngle = released;
  moveServo(locked);
  saveNeeded = true;
  Serial.printf("Angles: locked %u, released %u\n", locked, released);
  sendStatus();
}

}  // namespace

void setup() {
  Serial.begin(115200);

  prefsOk = prefs.begin("airbrake-tmr", false);
  const uint32_t defaults = kLockedDefault | (uint32_t(kReleasedDefault) << 8);
  const uint32_t stored = prefsOk ? prefs.getUInt("servo", defaults) : defaults;
  uint8_t locked = stored & 0xFF, released = (stored >> 8) & 0xFF;
  bool open = stored & 0x10000;
  if (locked > 180 || released > 180 || abs(int(locked) - int(released)) < kMinSeparation) {
    locked = kLockedDefault;
    released = kReleasedDefault;
    open = false;
  }
  lockedAngle = locked;
  releasedAngle = released;

  // A timer never survives a restart: the board always starts unarmed.
  // If it was released before, it stays released until you press Relock.
  if (ledcAttach(kServoPin, 50, 14) && moveServo(open ? released : locked)) {
    state = open ? kReleased : kLocked;
  } else {
    state = kFault;
  }

  xTaskCreate(releaseTask, "release", 3072, nullptr, 3, nullptr);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(kSsid, kPassword, 1, 0, 2);

  web.on("/", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send_P(200, "text/html; charset=utf-8", kPage);
  });
  // Answer phone "is there internet?" checks so the phone stays on this network
  // instead of dropping it or sending requests over mobile data.
  web.on("/generate_204", HTTP_GET, [] { web.send(204); });   // Android
  web.on("/gen_204", HTTP_GET, [] { web.send(204); });        // Android
  web.on("/hotspot-detect.html", HTTP_GET, [] {               // iPhone
    web.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
  });
  web.on("/status", HTTP_GET, sendStatus);
  web.on("/arm", HTTP_POST, handleArm);
  web.on("/cancel", HTTP_POST, handleCancel);
  web.on("/test", HTTP_POST, handleTestRelease);
  web.on("/relock", HTTP_POST, handleRelock);
  web.on("/angles", HTTP_POST, handleAngles);
  web.onNotFound([] { reject(404, "Not found"); });
  web.begin();
  dns.start(53, "*", WiFi.softAPIP());  // Every web address points at this board.

  Serial.printf("Airbrake timer ready. Wi-Fi \"%s\", open http://%s  (state %s)\n", kSsid,
                WiFi.softAPIP().toString().c_str(), kStateNames[state.load()]);
}

void loop() {
  dns.processNextRequest();
  web.handleClient();
  if (saveNeeded.exchange(false)) saveState();
  delay(2);
}
