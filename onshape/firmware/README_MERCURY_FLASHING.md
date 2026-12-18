# Custom Mercury firmware + ESP-NOW airbrake link: how to flash (for whoever has the altimeter)

Three Arduino sketches in this folder:

| Folder | Goes on | What it does |
|---|---|---|
| `mercury_probe/` | the Mercury, FIRST | identifies the chip and finds the pressure sensor and its pins. Changes nothing permanent except the program. |
| `mercury_custom/` | the Mercury | altimeter: height, launch / burnout / apogee / landing, flight log, the release decision, sends HOLD / RELEASE over **ESP-NOW** |
| `airbrake_servo_rx/` | the airbrake ESP32 (XIAO ESP32-C3) | holds the latch locked; releases the fins once on RELEASE and stays released; Serial / Wi-Fi control still works |

**The airbrake is ONE-WAY.** The servo holds a latch; past about 14 deg the fins are released and cannot be pulled back.
There is no "close" and no "30 % open". The firmware makes one decision in coast (release now, or keep waiting), and once
released it stays released on both boards. Every release test means putting the fins back and re-locking (see 6 and 7).

**Important, read first**
* This replaces Altimeter Cloud's own firmware. Their firmware is not public, so its features (their app, cloud upload, their settings) are NOT copied;
  `mercury_custom` re-implements the usual altimeter functions itself. **Back up the original firmware first (step 2) so you can put it back.**
  Keep that backup file private (it is Altimeter Cloud's software); do not put it in a public repo.
* ESP-NOW only exists on Espressif chips (ESP32, -C3, -S3...). If step 1 shows a Raspberry Pi RP2040 or anything else, STOP and send the
  result: the link would have to use plain Wi-Fi instead, and the code changes.
* Nothing connected to the altimeter's output terminals (no e-matches / pyro charges, no servo) while testing.
* This is new, untested flight software. Ground-test it fully (step 6) before any flight, and fly it first with the airbrake locked closed.

**Already known (from the stock firmware backup, 2026-12-11):** the Mercury V1 is an **ESP32-C6** with 4 MB flash, so ESP-NOW works.
It has an ST LSM6-family IMU and a **BMP388** (board revision 1) or **BMP581** (revision 3 and later) pressure sensor; both are supported.
Steps 1 and 2 are done for this board: the backup checks out (bootloader and app checksums valid).
**Pins are known and already filled in** (`board_config.h`): sensor power VACC = GPIO 20 (driven HIGH, 100 ms wait), I2C SDA = GPIO 21,
SCL = GPIO 22, BMP581 at 0x47 (BMP390 at 0x77 on older boards), LSM6DSO32 IMU at 0x6B, battery sense GPIO 0 (x2) with GPIO 18 LOW.
So steps 3 and 4 are optional: go straight to step 5.

## 0. Install (once)
1. Arduino IDE 2: https://www.arduino.cc/en/software
2. File > Preferences > "Additional boards manager URLs":
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
3. Boards Manager: install **esp32 by Espressif Systems**, version **3.x** (the ESP32-C6 needs 3.x; tested with 3.3.13). No other libraries are needed.
4. Get these files: the whole `onshape/firmware` folder of the repo (Code > Download ZIP on GitHub, branch `main`, or the zip you were sent).

## 1. What chip is it?
Plug the Mercury in by USB. In a terminal (Arduino installs esptool; or `pip install esptool`):
```
esptool --chip auto --port <PORT> flash_id
```
(`<PORT>` = what Tools > Port shows, e.g. `/dev/cu.usbmodem1101` or `COM5`. On some installs the command is `esptool.py`.)
It prints `Chip is ESP32-C3 / ESP32-S3 / ESP32 ...`, the MAC and `Detected flash size: 4MB` (or 8MB, 16MB). Write these down.
If it says it cannot connect: hold the board's BOOT button while plugging in, then retry. If there is no BOOT button and it never connects,
the chip may not be an ESP32: check for a drive called RPI-RP2 (= RP2040) and stop here.

## 2. Back up the original firmware (do not skip)
```
esptool --chip auto --port <PORT> read_flash 0 ALL mercury_stock_backup.bin
```
(Older esptool without `ALL`: use the size from step 1: 4MB = `0x400000`, 8MB = `0x800000`, 16MB = `0x1000000`.)
**To restore it later:** `esptool --chip auto --port <PORT> write_flash 0 mercury_stock_backup.bin`
**Keep the backup private.** Besides Altimeter Cloud's software it contains the Wi-Fi names and passwords saved on the
altimeter, its settings and its recorded flights. Never commit it to the repo or share it.

## 3. Run the probe
1. Open `mercury_probe/mercury_probe.ino`. Tools > Board: the generic board for your chip
   (Mercury V1: **ESP32C6 Dev Module**; otherwise ESP32C3 / ESP32S3 / ESP32 Dev Module); Tools > **USB CDC On Boot: Enabled**,
   Flash Size **4MB**, Partition Scheme **Default 4MB with spiffs** (the flight logs live in that partition).
2. Upload, open the Serial Monitor at **115200**, press the reset button if nothing shows.
3. Copy everything between `MERCURY PROBE` and `END OF PROBE` and send it back. It shows lines like
   `SDA=GPIO8 SCL=GPIO9 -> 1 device(s)   0x77 BMP390 pressure`.

## 4. Set the board pins
In `mercury_custom/board_config.h` set `PIN_SDA` and `PIN_SCL` to the pressure-sensor line from the probe (and `PIN_LED` / `PIN_BUZZER`
if known; otherwise leave -1). Set `TARGET_APOGEE_M`, and if you can, `ROCKET_MASS_KG`, `CDA_CLOSED_M2` and `CDA_OPEN_M2`
(see "How the release decision works" below). If the probe says MS5607 rather than MS5611, tell us (slightly different maths).

## 5. Flash
* Mercury: open `mercury_custom/mercury_custom.ino`, same board settings as step 3, Upload.
  Serial Monitor should print `pressure sensor: BMP390 OK` (or similar) and `ready`.
* Airbrake ESP32: open `airbrake_servo_rx/airbrake_servo_rx.ino`, Tools > Board **XIAO_ESP32C3**, USB CDC On Boot **Enabled**, Upload.
  Both files `airbrake_link.h` must be identical; change `AB_GROUP_KEY` in both to your own number so other teams' boards are ignored.

**Start-up (why it no longer "launches" on the bench):** at power-up the Mercury switches the sensors on, throws away the first
1.5 s of readings, then waits until two 1-second pressure averages agree within 0.25 hPa (about 2 m) before taking that as the pad
(0 m); the Serial Monitor prints `pad pressure ... (settled after N s)`. For the next 5 s it keeps re-zeroing and ignores launches
(`"armed_in_s"` on the page counts down). The height filter starts at the first real reading instead of jumping from 0. A launch then needs
height > 10 m AND climbing > 8 m/s for 3 readings AND (if the IMU answered) more than 2.5 g on the accelerometer in the last 3 s.
Re-zeroing (`r`, RE-ZERO + RE-ARM, bench test ON) uses the smoothed pressure and starts the 5 s again.

## 6. Ground test
1. Fins in, latch locked. Power both boards (the airbrake ESP32 always starts LOCKED). On a phone join Wi-Fi **MERCURY-AB**
   (password `mercury123`), open **192.168.4.1**. The page must show `"command":"HOLD"` and `"airbrake":"locked"` (the link works).
2. Walk the airbrake board 30-50 m away: `"link_s"` must stay below 1 s through the rocket body.
3. Release test (one-way): press **TEST RELEASE** (or type `release` in the Serial Monitor). The fins must come out and the page
   must show `"airbrake":"RELEASED"`. Press END TEST.
4. Re-arm: put the fins back, then on the airbrake ESP32 type `relock` in its Serial Monitor (or power-cycle it), then press
   **RE-ZERO + RE-ARM** on the Mercury page (or `r`). The page must show HOLD / locked again.
   The airbrake ignores a RELEASE until it has heard a HOLD after re-locking, so re-locking while the Mercury still says RELEASE is safe.
5. Check `"h"` stays near 0 m on the table and rises a few metres if you climb stairs. Leave it on the table 10 minutes:
   `"state"` must stay `PAD`. The page also shows `"vbat"` (battery volts), `"imu"` and `"accel_g"` (about 1.0 at rest).
6. Serial commands on the Mercury: `release` test release, `e` end test, `t300` target 300 m, `l` list logs, `d1` print log 1,
   `x` delete logs, `r` re-zero + re-arm. On the airbrake ESP32: `release`, `relock`, `s` status.

## 7. Bench test mode: fins release at 2 m (debug)
For testing on the ground without a launch. It is always OFF after a reset, so it cannot be left on by accident.
1. Fins in, latch locked. Web page: press **BENCH TEST ON (releases at 2 m)** (or type `b`). The current height becomes 0 m.
2. Lift the altimeter about 2 m (stairs, a ladder, a pole): at **2.0 m** the fins are released, once. Going back down changes nothing.
   Barometers wobble by 0.1-0.5 m, so give it a second.
3. No room to climb? Type a height in **Simulate height** (or `h2.5`) and the board acts as if it were there;
   **USE SENSOR** (or `h`) goes back to the real sensor.
4. To run it again: fins back in, `relock` on the airbrake ESP32, then BENCH TEST OFF and ON again.
5. Press **BENCH TEST OFF** (or `b` again) before flight. Each bench test is logged like a flight (`/flight_N.csv`).
The 2 m value is `DBG_RELEASE_M` at the bottom of `board_config.h`.

## How the release decision works
One decision, made once, in coast: after burnout + 1 s, above 60 m and still climbing. Releasing later always gives a higher
apogee, so the code waits for the last moment that still works:
* **Never release** if the rocket would not overshoot anyway (predicted apogee with fins locked <= target + 5 m).
* **With the drag model** (`ROCKET_MASS_KG`, `CDA_CLOSED_M2`, `CDA_OPEN_M2` filled in): release when the predicted apogee *with fins
  out* has risen to the target. Prediction: h + ln(1 + k v^2/g) / 2k, k = air density x CdA / (2 x mass), air density from the sensor.
  If that is already above the target at the first allowed moment, it releases at once (as close as the fins can get).
* **Without it** (mass left at 0): release as soon as it is allowed if h + v^2/2g > target + 5 m. Simple, but it always releases
  early, so the apogee comes out below the target.
* 3 samples in a row are needed, so one noisy reading cannot release the fins.
After release, both boards stay released whatever happens (apogee, landing, lost radio link). If the radio link is lost before the
decision, the airbrake simply stays locked. The log has the command, the airbrake's reply and both predictions for every sample.
