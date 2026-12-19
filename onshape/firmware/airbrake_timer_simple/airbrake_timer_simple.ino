// SIMPLE AIRBRAKE TIMER - Seeed XIAO ESP32-C3 + servo. No Wi-Fi, no phone.
//
// HOW TO USE
//   1. Set TIMER_SECONDS below and upload.
//   2. When it powers up, the servo goes to LOCKED.
//   3. Start the countdown, either way:
//        - press the XIAO's BOOT button once, or
//        - in the Serial Monitor (115200), type  go  and press Enter
//          (or  go 45  for a different time just this once).
//   4. When the time is up, the servo moves to RELEASED and stays there.
//
//   Cancel: press BOOT again, or type  cancel .
//   Bench test: type  test  (releases now),  lock  (moves back to locked).
//
// WIRING: servo signal -> D2, servo +5V -> 5V, servo GND -> GND.
// The XIAO must have its own battery: if it loses power, the timer is lost.

const float TIMER_SECONDS  = 30;   // <-- your delay
const int   LOCKED_ANGLE   = 180;  // fins held
const int   RELEASED_ANGLE = 110;  // fins let go
const int   SERVO_PIN      = D2;   // GPIO4
const int   BUTTON_PIN     = 9;    // XIAO ESP32-C3 BOOT button

enum State { LOCKED, COUNTING, RELEASED };
State state = LOCKED;
unsigned long startMs = 0, durationMs = 0, lastPrint = 0;
bool buttonWasDown = false;
unsigned long buttonChangedMs = 0;
char line[24];
int lineLen = 0;

void say(const char* text) {
  Serial.println(text);  // Never waits: dropped if no computer is listening.
}

void moveServo(int angle) {
  unsigned long pulseUs = 600 + angle * 10;              // 0 deg = 600 us, 180 deg = 2400 us
  ledcWrite(SERVO_PIN, (pulseUs * 16383 + 10000) / 20000);  // 50 Hz, 14-bit
}

void startTimer(float seconds) {
  if (state != LOCKED) { say("Not started: type  lock  first."); return; }
  if (!(seconds >= 1 && seconds <= 3600)) { say("Use 1 to 3600 seconds."); return; }
  durationMs = (unsigned long)(seconds * 1000 + 0.5f);
  startMs = millis();
  lastPrint = startMs;
  state = COUNTING;
  Serial.printf("COUNTDOWN STARTED: %.1f s. You can unplug the USB now.\n", seconds);
}

void cancelTimer() {
  if (state != COUNTING) { say("No countdown running."); return; }
  state = LOCKED;
  say("Countdown CANCELLED. Still locked.");
}

void releaseNow() {
  moveServo(RELEASED_ANGLE);
  state = RELEASED;
  say("RELEASED.");
}

void lockNow() {
  moveServo(LOCKED_ANGLE);
  state = LOCKED;
  say("LOCKED.");
}

void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd == "go") startTimer(TIMER_SECONDS);
  else if (cmd.startsWith("go ")) startTimer(cmd.substring(3).toFloat());
  else if (cmd == "cancel" || cmd == "c") cancelTimer();
  else if (cmd == "test") { if (state == LOCKED) releaseNow(); else say("Only when locked and not counting."); }
  else if (cmd == "lock") { if (state == COUNTING) say("Cancel the countdown first."); else lockNow(); }
  else if (cmd.length()) say("Commands: go, go <seconds>, cancel, test, lock");
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // Printing never delays the timer, even with USB unplugged.
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  ledcAttach(SERVO_PIN, 50, 14);
  moveServo(LOCKED_ANGLE);
  delay(1500);  // Give the Serial Monitor time to connect.
  Serial.printf("Airbrake timer ready. LOCKED. Timer = %.1f s.\n"
                "Press BOOT or type  go  to start.\n", TIMER_SECONDS);
}

void loop() {
  const unsigned long now = millis();

  // 1. The timer. Checked first, every loop.
  if (state == COUNTING && now - startMs >= durationMs) releaseNow();

  // 2. Status printout: every second while counting, every 5 s otherwise.
  if (state == COUNTING && now - lastPrint >= 1000) {
    lastPrint = now;
    Serial.printf("%.0f s left\n", (durationMs - (now - startMs)) / 1000.0f);
  } else if (state != COUNTING && now - lastPrint >= 5000) {
    lastPrint = now;
    if (state == LOCKED) Serial.printf("LOCKED. Timer %.1f s. Press BOOT or type  go\n", TIMER_SECONDS);
    else say("RELEASED. Type  lock  or power-cycle to reset.");
  }

  // 3. BOOT button: press to start, press again to cancel.
  const bool down = digitalRead(BUTTON_PIN) == LOW;
  if (down != buttonWasDown && now - buttonChangedMs > 50) {
    buttonWasDown = down;
    buttonChangedMs = now;
    if (down) {
      if (state == LOCKED) startTimer(TIMER_SECONDS);
      else if (state == COUNTING) cancelTimer();
    }
  }

  // 4. Serial Monitor commands (read without waiting, so the timer is never delayed).
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[lineLen] = 0;
      handleCommand(String(line));
      lineLen = 0;
    } else if (lineLen < (int)sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }
}
