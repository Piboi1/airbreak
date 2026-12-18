// board_config.h - board pins and flight settings. Filled in for the Mercury V1 (ESP32-C6, board target "ESP32C6 Dev Module").
// Pins from Altimeter Cloud's Mercury V1 GPIO definitions, confirmed on the bench (BMP581 found, live pressure readings).
#pragma once

// ---- sensors: barometer and IMU share one I2C bus, powered through a switch ----
#define PIN_SENSOR_EN  20      // VACC: HIGH = sensors powered. Driven HIGH, then 100 ms wait, before the sensors are started
#define PIN_SDA        21
#define PIN_SCL        22
#define BARO_ADDR      0       // 0 = find it automatically (0x77, 0x76, 0x47, 0x46). Mercury V1: BMP581 at 0x47, older boards BMP390 at 0x77
#define IMU_ADDR       0x6B    // ST LSM6DSO32 accelerometer + gyroscope (only the accelerometer is used: launch confirmation)
// ---- battery voltage: GPIO 0 = ADC through a 1:2 divider, GPIO 18 = divider ground (driven LOW to measure) ----
#define PIN_VBAT_ADC   0
#define PIN_VBAT_GND   18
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
#define LAUNCH_ARM_MS      5000     // no launch detection for this long after power-up / re-arm (sensor settling, pad zero)
#define LAUNCH_ACCEL_G        2.5f  // launch also needs the accelerometer to have read more than this (g) in the last LAUNCH_ACCEL_WINDOW_MS
#define LAUNCH_ACCEL_WINDOW_MS 3000 //   (motor ignition). If the IMU is not found, launch is detected from pressure alone.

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
