# Handoff: teach the Mercury firmware (Socratic tutoring session)

**For the next agent.** The user wants to master the custom Mercury altimeter firmware + ESP-NOW airbrake link, well enough to answer
any question about its code, architecture, sensor connection and flashing. Run it as a Socratic tutoring session (use the
`socratic-tutor` skill if available): one question at a time, wait for the answer, no hints after the question, strict levels 0-5,
target 4/5 on every subskill (5/5 if the user asks for full mastery), spaced review, final mixed assessment.

**Status at handoff (2026-12-11):** subskill list agreed, diagnostic NOT started. Question 1 had been asked but not answered:
*"There are three separate programs in the firmware package. Name the three and say which physical board each is uploaded to."*
Start by re-asking it, then 2-4 more diagnostic questions (easy to hard), then show the skill map and propose a starting point.

## Code (read it before teaching; quote it in exercises)
Repo `github.com/Piboi1/airbreak`, branch `main` (same as `claude/nice-maxwell-1lmh2h`), folder `onshape/firmware/`:
* `mercury_custom/` - altimeter firmware: `mercury_custom_main.cpp` (logic), `baro.h` (sensor drivers), `board_config.h` (pins + settings), `airbrake_link.h` (radio message)
* `airbrake_servo_rx/` - servo ESP32 receiver: `airbrake_servo_rx_main.cpp`, `airbrake_link.h` (identical copy)
* `mercury_probe/` - board identifier: `mercury_probe_main.cpp`
* `README_MERCURY_FLASHING.md` - the user's friend's step-by-step guide; `mercury_firmware.zip` - the shareable bundle
* Each folder's `.ino` is a one-line stub; the code is in the `.cpp` (so it compiles the same with any Arduino ctags). All three
  compile on ESP32 Arduino core 2.0.9 for ESP32-C3 / ESP32-S3 / classic ESP32; core 3.x paths are written (`#if ESP_ARDUINO_VERSION_MAJOR >= 3`) but untested.
  Nothing has run on real hardware.

## Subskills (the skill map)
1. Big picture: 3 programs, which board, data flow
2. Flashing and backup: esptool chip check, read_flash backup / write_flash restore, probe, `board_config.h`
3. Sensor connection: I2C pins/addresses, chip-ID detection, the three drivers
4. Altitude maths: barometric formula, pad zero (p0), alpha-beta filter
5. Flight state machine: PAD -> BOOST -> COAST -> DESCENT -> LANDED
6. Airbrake decision and safety locks
7. ESP-NOW link: message struct, checksum, group key, channel, broadcast, 20 Hz, status reply
8. Servo side: LEDC PWM, % -> angle, manual controls, link-loss behaviour
9. Logging, web page, bench test mode

## Answer key (facts the user must end up knowing)
**1. Architecture.** `mercury_probe` and `mercury_custom` go on the Mercury V1 altimeter (only if its chip is an Espressif ESP32-family
chip); `airbrake_servo_rx` goes on the airbrake's XIAO ESP32-C3 that drives the MG90S. Data: pressure sensor -(I2C)-> Mercury ->
height/speed/state -> airbrake % command -(ESP-NOW broadcast, 20 Hz)-> servo ESP32 -(50 Hz PWM)-> servo; servo ESP32 replies with its
position (STATUS message, every 0.5 s) -> shown on the Mercury web page and logged. Power: the servo side runs from 1S LiPo -> switch -> 5.0 V boost.
Why this split: the Mercury doesn't fit in the airbrake casing; ESP-NOW needs no router and no pairing, so the two boards talk wirelessly.

**2. Flashing.** Altimeter Cloud's firmware is closed: `mercury_custom` re-implements typical features, it does not copy theirs.
Order: (1) `esptool --chip auto --port P flash_id` = which chip + flash size (if RP2040 / not Espressif: stop, ESP-NOW impossible,
would need plain Wi-Fi); (2) backup `read_flash 0 ALL mercury_stock_backup.bin` (or size 0x400000 etc.), restore `write_flash 0 file`,
keep the backup private; (3) upload `mercury_probe`, copy its Serial output; (4) set `PIN_SDA`/`PIN_SCL` (+ LED/buzzer) in
`board_config.h`; (5) upload `mercury_custom` (generic ESP32C3/ESP32S3/ESP32 Dev Module, USB CDC On Boot enabled for C3/S3) and
`airbrake_servo_rx` (XIAO_ESP32C3); same `AB_GROUP_KEY` in both `airbrake_link.h`; (6) ground test. Nothing on the output terminals (no e-matches) during the probe.

**3. Sensor.** I2C = 2 wires (SDA data, SCL clock), devices answer at 7-bit addresses; barometers sit at 0x76/0x77. The probe tries every
"safe" GPIO pair (flash/PSRAM/USB pins excluded per chip), scans addresses 0x08-0x77, and names chips by ID registers: reg 0xD0 =
0x58 BMP280, 0x60 BME280, 0x55 BMP180; reg 0x00 = 0x50 BMP388, 0x60 BMP390; reg 0x0D = 0x1x DPS310; no ID -> probably MS5611/MS5607;
0x5C/0x5D LPS22 (WHO_AM_I 0x0F); 0x68/0x69 IMU. `baro.h` `begin()` does the same detection at 0x77 then 0x76 and picks a driver:
BMP280 (reads 24 calibration bytes at 0x88, config 0xF5=0x08 IIR x4, ctrl 0xF4=0x57 temp x2 / press x16 / normal mode, ~26 Hz, datasheet float maths);
BMP388/390 (21 cal bytes at 0x31, OSR 0x1C=0x03, ODR 0x1D=0x02 50 Hz, IIR 0x1F=0x04, power 0x1B=0x33, waits for the data-ready bit, float maths);
MS5611 (reset 0x1E, 6 PROM words, alternate temperature D2 / pressure D1 conversions 10 ms each = non-blocking state machine, 1st-order
compensation + low-temperature correction; MS5607 needs different shifts - flagged). Every driver gives `pressurePa` and `tempC`;
`update()` returns true only when a new sample exists.

**4. Altitude.** h_raw = 44330 x (1 - (p / p0)^0.190295) (international barometric formula); p0 = average of 50 samples at boot
(pad = 0 m), and on PAD it slowly follows the weather (p0 = 0.999 p0 + 0.001 p) only while h < 3 m and |v| < 1 m/s. Alpha-beta filter per
sample: predict h += v dt; residual r = z - h; h += 0.30 r; v += 0.06 r / dt; accel estimate aEst = 0.8 aEst + 0.2 (dv/dt). Why filter:
baro noise (0.1-1 m) would make raw dh/dt useless for speed. Trade-off: bigger alpha/beta = faster but noisier. dt is clamped (bad dt -> 0.04 s).

**5. State machine** (`step()`, runs once per new pressure sample): PAD -> BOOST when h > LAUNCH_ALT_M (10 m) AND v > LAUNCH_VZ_MS
(8 m/s) for 3 samples in a row (opens a new log file, t=0); BOOST -> COAST when aEst < -12 m/s2 after 0.5 s, or MAX_BURN_MS (5 s) at the
latest (= burnout); COAST -> DESCENT when v < -1 m/s or h < hMax - 5 m for 3 samples (= apogee, airbrake closed); DESCENT -> LANDED when
|v| < 1 and h < 30 m for 5 s (log closed). Counters ("3 samples") reject single noisy readings.

**6. Airbrake decision** (COAST only): predicted apogee = h + v^2 / (2 x 9.81) (ballistic, ignores drag, so it over-predicts = brakes
earlier/more). Allowed only after DEPLOY_DELAY_MS (1 s) after burnout AND above MIN_DEPLOY_ALT_M (60 m). Open (100 %) if predicted >
target + BRAKE_HYST_M (5 m); close (0 %) if predicted < target; in between keep the last value (hysteresis stops flutter). Closed in every
other state. Target = TARGET_APOGEE_M (300) or the saved web value (Preferences). Safety: ground tests (`/test`, `o`/`c`) refused in flight;
target/zero/bench changes only on the ground; bench mode off after every reset.

**7. ESP-NOW.** `AbMsg` (packed, 22 bytes): magic 0x4B524241 "ABRK", key AB_GROUP_KEY, version 1, cmd (0 STATUS, 1 CLOSE, 2 OPEN,
3 ANGLE), angle 0-100 %, state, seq, alt_cm, vz_cms, check (shift-xor checksum of every byte before it). `abValid()` checks magic, key,
version and checksum: rejects other teams, old versions and corrupted packets. Both boards: Wi-Fi AP+STA, channel AB_CHANNEL = 1 (ESP-NOW
and the web page must share the radio's channel). Mercury sends to the broadcast address FF:FF:FF:FF:FF:FF every 50 ms (no MAC pairing
needed; the group key does the filtering); sends AB_CMD_ANGLE with the current % (test override if a ground test is running). Servo side
accepts ANGLE/OPEN/CLOSE, stores the % in `pendingPct` (callback runs in the Wi-Fi task: keep it short) and applies it in `loop()`; it adds
the sender as a peer and replies STATUS with its current % every 0.5 s. Commands are absolute and repeated 20x/s, so a lost packet doesn't matter.

**8. Servo side.** No servo library: LEDC hardware PWM, 50 Hz (20 ms), 14-bit; pulse 500-2400 us mapped to 0-180 deg
(duty = us x (2^14 - 1) / 20000); REVERSED mirrors the angle; % -> deg between CLOSED_DEG (0) and OPEN_DEG (66). Moves straight to the target
(servo's own top speed). Pin: GPIO3 (XIAO D1) on C3, 18 otherwise. Manual: Serial `o` `c` `s` `0..100`, Wi-Fi AP "AIRBRAKE" / 192.168.4.1
with O/C keys. Link loss: keeps the last position (deliberate; change in `loop()` to close on timeout). Prints its MAC at boot.

**9. Logging, web, bench.** LittleFS (flash file system), `/flight_N.csv` per flight (t_ms, state, pressure, height, vz, brake %, airbrake-reported %,
target), flushed every second, written only between launch and landing (and in bench mode); download over the web or `d N` in Serial.
Web: AP "MERCURY-AB" / mercury123, 192.168.4.1: live JSON status twice a second, TEST OPEN/CLOSE/END, target height, zero, logs, bench test.
Serial: o, c, e, tNNN, r, l, dN, x, b, hN.N. Bench test (`b` or button, ground only, off after reset): zero at switch-on, airbrake opens at
DBG_OPEN_M 2.0 m and closes below DBG_CLOSE_M 1.0 m, ignoring the flight states; `hN.N` / "Simulate height" fakes the height (filter still runs),
`h` / USE SENSOR returns to the real sensor.

## Good questions / traps to use
* Why broadcast + group key instead of pairing by MAC? (sharing: no MACs to type; trade-off: anyone with the key and channel can command it)
* What happens if the two boards are on different Wi-Fi channels? (nothing arrives)
* Why is the over-predicting apogee formula the safe direction? What does drag do to the real apogee?
* Why does PAD only update p0 when nearly still? What goes wrong if it always tracked? (it would track the climb -> no launch)
* What does the 3-sample counter protect against? What does it cost (latency)?
* Why is the servo command repeated 20x/s with an absolute value rather than "open once"?
* Why can't the ESP-NOW callback move the servo directly / do heavy work?
* MS5611 vs BMP390 at the same address: how does the code tell them apart? What if a BME280 is fitted (0x60 at 0xD0, also 0x60 BMP390 at 0x00)?
  (`begin()` checks 0xD0 first, so a BME280 is caught there; a BMP390 reads 0x00 = 0x60 and something else at 0xD0)
* Why must the Mercury's stock firmware be backed up, and what is lost by flashing ours?
* Why does the duty formula use 20000? What changes if the servo needs 1000-2000 us?
* Bench mode: why is it forced off after reset, and why is it refused in flight?
* What breaks if `airbrake_link.h` differs between the two boards? (version/size/key mismatch -> every packet rejected)

## Known limits to be honest about
Board pins unknown until the probe runs; Mercury chip unverified (photo pad names "GP6/GP7" hint RP2040 - then no ESP-NOW);
MS5607 maths differs; untested on hardware; burnout detection from a barometer alone is crude (5 s fallback); no drag model in the prediction;
apogee/landing thresholds not tuned on real flights.
