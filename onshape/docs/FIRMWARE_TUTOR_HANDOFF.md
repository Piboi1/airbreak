# Handoff: teach the Mercury firmware (Socratic tutoring session)

**For the next agent.** The user wants to master the custom Mercury altimeter firmware + ESP-NOW airbrake link, well enough to answer
any question about its code, architecture, sensor connection and flashing. Run it as a Socratic tutoring session (use the
`socratic-tutor` skill if available): one question at a time, wait for the answer, no hints after the question, strict levels 0-5,
target 4/5 on every subskill (5/5 if the user asks for full mastery), spaced review, final mixed assessment.

**Firmware changed after this handoff was first written (2026-12-11): the airbrake is a ONE-WAY fin release.** The servo
holds a latch; past ~14 deg the fins are released for good. No closing, no percentages. Sections 6-9 below describe the new code.

**Board identified from the stock backup (2026-12-15):** the Mercury V1 is an ESP32-C6 (4 MB flash, needs ESP32 Arduino core 3.x),
ST LSM6-family IMU, pressure sensor BMP388 (rev 1) or BMP581 (rev 3+, I2C 0x46/0x47, chip ID 0x50 at register 0x01, compensated
on-chip: pressure = raw / 64 Pa, temperature = raw / 65536 C). `baro.h` and the probe now handle the BMP581.
**Pins (2026-12-18, Altimeter Cloud + bench):** VACC sensor power GPIO 20 (HIGH + 100 ms), SDA 21, SCL 22, BMP581 0x47 (BMP390 0x77 older),
LSM6DSO32 0x6B, battery GPIO 0 x2 with GPIO 18 LOW. Bench bug found and fixed: false launches at start-up (VACC never switched on,
pad zero averaged while the sensor was settling, filter started at 0 m so a pad-zero error looked like a fast climb, launch armed at once).
Now: settle + 2 agreeing 1 s averages, filter seeded at the first reading, 5 s arm delay with fast re-zero, spike filter (>20 hPa/sample),
range check 30-110 kPa, launch also needs >2.5 g from the LSM6DSO32 in the last 3 s (pressure only if the IMU is missing). All three programs compile on core 3.3.13 for ESP32-C6
(Mercury) and XIAO ESP32-C3 (airbrake): mercury_custom uses 87 % of the 1.25 MB app partition.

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
6. Release decision (one-way) and safety locks
7. ESP-NOW link: message struct, checksum, group key, channel, broadcast, 20 Hz, status reply
8. Servo side: LEDC PWM, lock/release latch, manual controls, link-loss behaviour
9. Logging, web page, bench test mode

## Answer key (facts the user must end up knowing)
**1. Architecture.** `mercury_probe` and `mercury_custom` go on the Mercury V1 altimeter (only if its chip is an Espressif ESP32-family
chip); `airbrake_servo_rx` goes on the airbrake's XIAO ESP32-C3 that drives the MG90S. Data: pressure sensor -(I2C)-> Mercury ->
height/speed/state -> HOLD or RELEASE command -(ESP-NOW broadcast, 20 Hz)-> servo ESP32 -(50 Hz PWM)-> servo latch; servo ESP32 replies
locked/released (STATUS message, every 0.5 s) -> shown on the Mercury web page and logged. Power: the servo side runs from 1S LiPo -> switch -> 5.0 V boost.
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
latest (= burnout); COAST -> DESCENT when v < -1 m/s or h < hMax - 5 m for 3 samples (= apogee; a release stays released); DESCENT -> LANDED when
|v| < 1 and h < 30 m for 5 s (log closed). Counters ("3 samples") reject single noisy readings.

**6. Release decision** (COAST only, made once). Mechanism: past ~14 deg the latch lets the fins go and they cannot come back, so the
only choice is WHEN to release; releasing later always gives a higher apogee. `climbLeft(v, CdA)`: with the drag model
(ROCKET_MASS_KG, CDA_CLOSED_M2, CDA_OPEN_M2 all set) = ln(1 + k v^2/g) / 2k, k = rho CdA / 2m, rho = p / (287.05 T) from the sensor;
without it = v^2/2g (no drag, errs high). predClosed / predOpen = h + climbLeft with the locked / fins-out CdA. Allowed only DEPLOY_DELAY_MS
(1 s) after burnout, above MIN_DEPLOY_ALT_M (60 m), while v > 0. Release when predClosed > target + RELEASE_MARGIN_M (5 m) AND (no model OR
predOpen >= target), 3 samples in a row (`releaseCount`). So: never if it wouldn't overshoot; with the model at the last moment that still
reaches the target (at once if it's already too late); without the model as soon as allowed (lands low). `doRelease()` sets `released`
(latched; cleared only by `rearm()` on the ground: r / RE-ZERO + RE-ARM / bench on-off). Checked offline: rule lands on 300.7 m for a 300 m
target when reachable. Target = TARGET_APOGEE_M (300) or the saved web value. Safety: test release refused in flight (whole word `release`
on Serial, confirm dialog on the page); target/zero/bench changes only on the ground; bench mode off after every reset.

**7. ESP-NOW.** `AbMsg` (packed, 22 bytes): magic 0x4B524241 "ABRK", key AB_GROUP_KEY, version **2** (one-way protocol; version 1 boards
are rejected both ways), cmd (0 STATUS, 1 HOLD, 2 RELEASE), released (STATUS reply: 0 locked / 1 released), state, seq, alt_cm, vz_cms,
check (shift-xor checksum of every byte before it). `abValid()` checks magic, key, version and checksum: rejects other teams, old versions
and corrupted packets. Both boards: Wi-Fi AP+STA, channel AB_CHANNEL = 1 (ESP-NOW and the web page must share the radio's channel).
Mercury sends to the broadcast address FF:FF:FF:FF:FF:FF every 50 ms (no MAC pairing; the group key filters): RELEASE if `released` or a
ground test release is on, else HOLD. Servo side: HOLD sets `heardHold`; RELEASE sets `releaseRequested` only if a HOLD was heard since
boot/relock (callback runs in the Wi-Fi task: just set flags); `loop()` does the release. It adds the sender as a peer and replies STATUS
every 0.5 s. Commands repeat 20x/s, so a lost packet doesn't matter.

**8. Servo side.** No servo library: LEDC hardware PWM, 50 Hz (20 ms), 14-bit; pulse 500-2400 us mapped to 0-180 deg
(duty = us x (2^14 - 1) / 20000); REVERSED mirrors the angle. Two positions only: LOCK_DEG 0 (static_assert <= 7) and RELEASE_DEG 66
(static_assert >= 25, well past ~14). `servoBegin()` writes the LOCK duty before/at attach, so the first pulse is LOCK (no twitch).
`released` is a latch: false -> true only; after release the RELEASE pulse is re-sent every second (brown-out insurance). Re-lock only
by power-cycle or `relock` on Serial (fins back in first). Manual: Serial `release` / `relock` / `s`; Wi-Fi AP "AIRBRAKE" / 192.168.4.1
with a RELEASE button (confirm dialog). Link loss: locked stays locked, released stays released. Prints its MAC at boot.

**9. Logging, web, bench.** LittleFS (flash file system), `/flight_N.csv` per flight (t_ms, state, pressure, height, vz, release command, airbrake-reported released,
predicted apogee locked, predicted apogee open, target), flushed every second, written only between launch and landing (and in bench mode); download over the web or `d N` in Serial.
Web: AP "MERCURY-AB" / mercury123, 192.168.4.1: live JSON status twice a second, TEST RELEASE/END TEST, target height, RE-ZERO + RE-ARM, logs, bench test.
Serial: release, e, tNNN, r, l, dN, x, b, hN.N. Bench test (`b` or button, ground only, off after reset): re-arm + zero at switch-on, fins
released once at DBG_RELEASE_M 2.0 m (nothing happens going back down), ignoring the flight states; `hN.N` / "Simulate height" fakes the height (filter still runs),
`h` / USE SENSOR returns to the real sensor.

## Good questions / traps to use
* Why broadcast + group key instead of pairing by MAC? (sharing: no MACs to type; trade-off: anyone with the key and channel can command it)
* What happens if the two boards are on different Wi-Fi channels? (nothing arrives)
* Why does the code wait for the LAST moment that still reaches the target, instead of releasing early? (later = higher apogee; one shot)
* What happens without the drag model, and why does it always land below the target?
* Why must the airbrake hear a HOLD after `relock` before it obeys RELEASE? (relock while the Mercury still says RELEASE)
* Why does PAD only update p0 when nearly still? What goes wrong if it always tracked? (it would track the climb -> no launch)
* What does the 3-sample counter protect against? What does it cost (latency)?
* The fins can only release once, so why is RELEASE still repeated 20x/s? (lost packets; the receiver latches it)
* Why can't the ESP-NOW callback move the servo directly / do heavy work?
* MS5611 vs BMP390 at the same address: how does the code tell them apart? What if a BME280 is fitted (0x60 at 0xD0, also 0x60 BMP390 at 0x00)?
  (`begin()` checks 0xD0 first, so a BME280 is caught there; a BMP390 reads 0x00 = 0x60 and something else at 0xD0)
* Why must the Mercury's stock firmware be backed up, and what is lost by flashing ours?
* Why does the duty formula use 20000? What changes if the servo needs 1000-2000 us?
* Bench mode: why is it forced off after reset, why is it refused in flight, and why does it no longer "close below 1 m"?
* What breaks if `airbrake_link.h` differs between the two boards? (version/size/key mismatch -> every packet rejected)

## Known limits to be honest about
Board pins unknown until the probe runs; Mercury chip unverified (photo pad names "GP6/GP7" hint RP2040 - then no ESP-NOW);
MS5607 maths differs; untested on hardware; RELEASE_DEG 66 and the ~14 deg release point not yet checked on the real latch; drag numbers not measured; burnout detection from a barometer alone is crude (5 s fallback); 
apogee/landing thresholds not tuned on real flights.
