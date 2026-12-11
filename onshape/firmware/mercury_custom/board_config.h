// board_config.h - FILL THIS IN from the output of mercury_probe (see README_FLASHING.md). Nothing else needs editing.
#pragma once

// ---- I2C pins of the pressure sensor (from the probe: "SDA=GPIOx SCL=GPIOy -> ... pressure") ----
#define PIN_SDA        -1      // <-- set me, e.g. 8
#define PIN_SCL        -1      // <-- set me, e.g. 9
#define BARO_ADDR      0       // 0 = find it automatically at 0x76 or 0x77; or set 0x76 / 0x77
// ---- optional outputs on the board (leave -1 if unknown) ----
#define PIN_LED        -1      // status LED (active high)
#define PIN_BUZZER     -1      // buzzer (active high, simple on/off)

// ---- flight settings (can also be changed on the web page; the web value is saved and wins) ----
#define TARGET_APOGEE_M     300.0f   // the airbrakes try to stop the climb at this height above the pad
#define MIN_DEPLOY_ALT_M     60.0f   // never open below this height
#define DEPLOY_DELAY_MS     1000     // wait this long after motor burnout before the first opening
#define BRAKE_HYST_M          5.0f   // open above target+hyst, close below target (no flutter)
#define LAUNCH_ALT_M         10.0f   // launch detected above this height while climbing faster than LAUNCH_VZ
#define LAUNCH_VZ_MS          8.0f
#define MAX_BURN_MS        5000     // burnout assumed at the latest after this long

// ---- BENCH TEST MODE (switched on from the web page or with "b" in the Serial Monitor; always OFF after a reset) ----
// Ignores launch/burnout/apogee: the airbrake simply OPENS when the height above the zero point reaches DBG_OPEN_M
// and CLOSES again when it drops below DBG_CLOSE_M. Lift the board (or walk up stairs) to see it work.
#define DBG_OPEN_M    2.0f
#define DBG_CLOSE_M   1.0f
