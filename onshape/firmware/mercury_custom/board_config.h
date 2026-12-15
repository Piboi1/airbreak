// board_config.h - FILL THIS IN from the output of mercury_probe (see README_MERCURY_FLASHING.md). Nothing else needs editing.
// Known from the stock firmware backup (2026-12-11): the Mercury V1 is an ESP32-C6 with 4 MB flash, an ST LSM6-family IMU and
// a BMP388 (rev 1) or BMP581 (rev 3+) pressure sensor. The I2C pin numbers are NOT in the backup in readable form: run the probe.
#pragma once

// ---- I2C pins of the pressure sensor (from the probe: "SDA=GPIOx SCL=GPIOy -> ... pressure") ----
#define PIN_SDA        -1      // <-- set me, e.g. 8
#define PIN_SCL        -1      // <-- set me, e.g. 9
#define BARO_ADDR      0       // 0 = find it automatically (0x77, 0x76, 0x47, 0x46); or set it
// ---- optional outputs on the board (leave -1 if unknown) ----
#define PIN_LED        -1      // status LED (active high)
#define PIN_BUZZER     -1      // buzzer (active high, simple on/off)

// ---- flight settings (the target can also be changed on the web page; the web value is saved and wins) ----
// The airbrake is ONE-WAY: the fins are released once and stay out. So the code makes a single decision in coast:
// release now, or keep waiting. There is no closing again and no partial opening.
#define TARGET_APOGEE_M     300.0f   // aim: the apogee should come out at this height above the pad
#define RELEASE_MARGIN_M      5.0f   // never release unless the rocket would overshoot the target by more than this with fins locked
#define MIN_DEPLOY_ALT_M     60.0f   // never release below this height
#define DEPLOY_DELAY_MS     1000     // wait this long after motor burnout before a release is allowed
#define LAUNCH_ALT_M         10.0f   // launch detected above this height while climbing faster than LAUNCH_VZ
#define LAUNCH_VZ_MS          8.0f
#define MAX_BURN_MS        5000     // burnout assumed at the latest after this long

// ---- drag model for the release timing (optional, but needed to hit the target rather than just "release early") ----
// Fill in all three to use it. With all three set, the fins are released at the LAST moment that still brings the
// apogee down to the target: when the predicted apogee with fins OUT has risen to the target.
// Leave ROCKET_MASS_KG at 0 and the code uses the simple rule: release as soon as it is allowed if the no-drag
// prediction (h + v^2/2g) is above target + margin. That always releases early and lands below the target.
#define ROCKET_MASS_KG        0.0f   // <-- mass in coast (after the motor burnt out), kg
#define CDA_CLOSED_M2         0.0f   // <-- drag coefficient x frontal area with fins locked, m^2 (e.g. Cd 0.45 x BT80 66 mm tube 0.00342 m^2 = 0.0015)
#define CDA_OPEN_M2           0.0f   // <-- the same with the fins out, m^2 (must be bigger than CDA_CLOSED_M2)

// ---- BENCH TEST MODE (switched on from the web page or with "b" in the Serial Monitor; always OFF after a reset) ----
// Ignores launch/burnout/apogee: the fins are RELEASED (once) when the height above the zero point reaches DBG_RELEASE_M.
// Lift the board (or walk up stairs) to see it work. To test again: put the fins back, re-lock the airbrake (power-cycle
// its ESP32 or type "relock" in its Serial Monitor), then switch bench test OFF and ON again.
#define DBG_RELEASE_M 2.0f
