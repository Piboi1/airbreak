// pad_wifi.h - when the phone Wi-Fi is on. Plain C++ so host_test can check it.
// Off 60 s after arming, to save battery on the pad. Comes back: after landing, when disarmed, for 3 minutes when the BOOT
// button is held, or for good if the servo board goes quiet while it is off. A power cycle also gives 60 s of Wi-Fi.
// It never changes during the ascent. The radio link to the servo board stays on in every case.
#pragma once
#include <stdint.h>

struct PadWifi {
  static const uint32_t OFF_AFTER_ARM_MS = 60000, BUTTON_MS = 180000, LINK_LOST_MS = 5000;
  bool on = true;
  // state = fc::State. needServo = the mode uses the servo board. Returns the wanted Wi-Fi state.
  bool update(uint32_t now, uint8_t state, bool sim, bool buttonHeld, bool needServo, bool linked) {
    const uint8_t PAD = 1, COAST = 3, DESCENT = 4;
    if (linked) linkAt = now;
    if (state != PAD) { inPad = false; if (state > PAD && state <= COAST) return on; }
    if (state < PAD || state > DESCENT || sim) return on = true;
    if (state == DESCENT) {                      // landing may not be detected (swinging in a tree): back on after 2 minutes
      if (!descending) { descending = true; descentAt = now; }
      if (now - descentAt > 120000) on = true;
      return on;
    }
    descending = false;
    if (!inPad) { inPad = true; keepOn = false; onSince = now; onFor = OFF_AFTER_ARM_MS; linkAt = now; on = true; }
    if (buttonHeld) { on = true; onSince = now; onFor = BUTTON_MS; }
    if (!on && needServo && now - linkAt > LINK_LOST_MS) { keepOn = true; on = true; }
    if (on && !keepOn && now - onSince >= onFor) { on = false; linkAt = now; }
    return on;
  }
  uint32_t secondsLeft(uint32_t now) const { return (inPad && on && !keepOn && now - onSince < onFor) ? (onFor - (now - onSince)) / 1000 : 0; }
 private:
  bool inPad = false, keepOn = false, descending = false;
  uint32_t onSince = 0, onFor = 0, linkAt = 0, descentAt = 0;
};
