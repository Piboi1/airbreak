// ab_link.h - radio messages between the Mercury flight computer (FC) and the XIAO servo board (SERVO), over ESP-NOW.
// The master copy is airbrake_v3/common/ab_link.h; tools/sync_common.sh copies it into both sketch folders.
// Both boards MUST be built with the same copy (the version number makes old boards ignore new ones and back).
//
// FC -> SERVO, 20 times a second, always (pad and flight): a HEARTBEAT that carries the flight state, the release command,
//   and the backup timer. The servo releases when release=1 and the FC is in flight (COAST or DESCENT).
//   If the heartbeats stop in flight, the servo runs the backup timer on its own clock (time since liftoff from the last
//   heartbeat) and releases at backup_ms.
// FC -> SERVO ground commands (TEST_RELEASE, RELOCK, SET_ANGLES): obeyed only while the FC heartbeat says SAFE or LANDED,
//   each command id only once.
// SERVO -> FC, 10 times a second and right after anything changes: STATUS (locked/released, angles, why it released).
#pragma once
#include <stdint.h>
#include <stddef.h>

#define AB_MAGIC    0x33424141UL    // "AAB3"
#define AB_VERSION  3
#define AB_CHANNEL  1               // Wi-Fi channel for ESP-NOW and the FC's phone page
#define AB_GROUP    0x7A31          // change on BOTH boards if another team at the launch runs this same code

// The two boards' MAC addresses (printed by each board at start-up). A board only obeys / listens to the other one.
// All zeros = accept any board with the right group number (handy if a board is swapped; less safe).
#define AB_FC_MAC     {0x9c, 0x13, 0x9e, 0xd5, 0xe2, 0xf4}   // our Mercury V1
#define AB_SERVO_MAC  {0x58, 0x8c, 0x81, 0xa9, 0x7b, 0x18}   // our XIAO ESP32-C3

enum AbType : uint8_t { AB_HEARTBEAT = 1, AB_STATUS = 2, AB_TEST_RELEASE = 3, AB_RELOCK = 4, AB_SET_ANGLES = 5 };
// FC flight states (same numbers as fc::State in flight_core.h)
enum AbFcState : uint8_t { AB_SAFE = 0, AB_PAD = 1, AB_BOOST = 2, AB_COAST = 3, AB_DESCENT = 4, AB_LANDED = 5 };
// why the servo released
enum AbWhy : uint8_t { AB_WHY_NONE = 0, AB_WHY_FC = 1, AB_WHY_BACKUP = 2, AB_WHY_TEST = 3, AB_WHY_SERIAL = 4, AB_WHY_BOOT = 5 };

typedef struct __attribute__((packed)) {
  uint32_t magic;          // AB_MAGIC
  uint16_t group;          // AB_GROUP
  uint8_t  version;        // AB_VERSION
  uint8_t  type;           // AbType
  uint16_t seq;            // counts up per sender
  uint8_t  state;          // HEARTBEAT: AbFcState
  uint8_t  release;        // HEARTBEAT: 1 = release now (latched by the servo). STATUS: 1 = fins released
  uint32_t since_liftoff_ms;  // HEARTBEAT: ms since liftoff (0xFFFFFFFF before liftoff)
  uint32_t backup_ms;      // HEARTBEAT: servo self-release time after liftoff if the link is lost (0 = off)
  int32_t  alt_cm;         // HEARTBEAT: height above pad
  int16_t  vz_cms;         // HEARTBEAT: vertical speed
  uint8_t  a;              // SET_ANGLES / STATUS: locked angle (deg)
  uint8_t  b;              // SET_ANGLES / STATUS: released angle (deg)
  uint16_t cmd_id;         // ground commands: a new number for each button press. STATUS: last command id done
  uint8_t  why;            // STATUS: AbWhy
  uint8_t  flags;          // STATUS: bit0 backup timer running, bit1 heard the FC in the last second, bit2 angles saved
  uint16_t check;          // checksum of everything before it
} AbMsg;

static inline uint16_t abChecksum(const AbMsg &m) {       // CRC-16/CCITT
  const uint8_t *p = (const uint8_t *)&m; uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < sizeof(AbMsg) - 2; i++) {
    crc ^= (uint16_t)p[i] << 8;
    for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}
static inline void abSeal(AbMsg &m) { m.magic = AB_MAGIC; m.group = AB_GROUP; m.version = AB_VERSION; m.check = abChecksum(m); }
static inline bool abValid(const uint8_t *data, int len) {
  if (len != (int)sizeof(AbMsg)) return false;
  const AbMsg &m = *(const AbMsg *)data;
  return m.magic == AB_MAGIC && m.group == AB_GROUP && m.version == AB_VERSION && m.check == abChecksum(m);
}
// An ESP32's Wi-Fi hotspot uses its printed (base) MAC + 1 in the last byte. The Mercury sends from its hotspot, so the
// servo board must accept both the base address and base + 1 of the Mercury.
static inline bool abMacMatch(const uint8_t *mac, const uint8_t *want) {
  bool any = true; for (int i = 0; i < 6; i++) if (want[i]) any = false;
  if (any) return true;
  for (int i = 0; i < 5; i++) if (mac[i] != want[i]) return false;
  return mac[5] == want[5] || mac[5] == (uint8_t)(want[5] + 1);
}
