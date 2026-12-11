// airbrake_link.h - the radio message shared by the altimeter (sender) and the airbrake servo ESP32 (receiver).
// Keep this file IDENTICAL in both sketch folders (mercury_custom/ and airbrake_servo_rx/).
//
// The airbrake is ONE-WAY: the servo holds a latch, and once it turns past about 14 deg the fins are released for good.
// They cannot be pulled back in flight and there is no "half open". So the link has only two commands:
//   HOLD    = keep the latch locked (sent all the time until the decision is made)
//   RELEASE = release the fins now (sent repeatedly after the decision; the receiver latches it and never goes back on its own)
#pragma once
#include <stdint.h>

#define AB_MAGIC     0x4B524241UL   // "ABRK"
#define AB_VERSION   2              // 2 = one-way release protocol (version 1 boards are ignored, and ignore us)
#define AB_CHANNEL   1              // Wi-Fi channel used by BOTH boards (ESP-NOW and the set-up web pages)
#define AB_GROUP_KEY 0x5EED2026UL   // change this to your own number on BOTH boards so other teams' boards are ignored

enum AbCmd : uint8_t { AB_CMD_STATUS = 0, AB_CMD_HOLD = 1, AB_CMD_RELEASE = 2 };
enum AbState : uint8_t { AB_PAD = 0, AB_BOOST = 1, AB_COAST = 2, AB_DESCENT = 3, AB_LANDED = 4, AB_TEST = 5 };

typedef struct __attribute__((packed)) {
  uint32_t magic;      // AB_MAGIC
  uint32_t key;        // AB_GROUP_KEY
  uint8_t  version;    // AB_VERSION
  uint8_t  cmd;        // AbCmd
  uint8_t  released;   // STATUS reply from the airbrake: 1 = fins released, 0 = latch locked (unused in HOLD / RELEASE)
  uint8_t  state;      // AbState of the sender
  uint16_t seq;        // increments every message
  int32_t  alt_cm;     // altitude above the pad, cm
  int16_t  vz_cms;     // vertical speed, cm/s
  uint16_t check;      // simple checksum of all bytes before it
} AbMsg;

static inline uint16_t abChecksum(const AbMsg &m) {
  const uint8_t *p = (const uint8_t *)&m; uint16_t s = 0x1D0F;
  for (size_t i = 0; i < sizeof(AbMsg) - sizeof(uint16_t); i++) s = (uint16_t)((s << 3) ^ (s >> 13) ^ p[i]);
  return s;
}
static inline bool abValid(const AbMsg &m) {
  return m.magic == AB_MAGIC && m.key == AB_GROUP_KEY && m.version == AB_VERSION && m.check == abChecksum(m);
}
