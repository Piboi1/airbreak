# Custom Mercury firmware + ESP-NOW airbrake link: how to flash (for whoever has the altimeter)

Three Arduino sketches in this folder:

| Folder | Goes on | What it does |
|---|---|---|
| `mercury_probe/` | the Mercury, FIRST | identifies the chip and finds the pressure sensor and its pins. Changes nothing permanent except the program. |
| `mercury_custom/` | the Mercury | altimeter: height, launch / burnout / apogee / landing, flight log, airbrake control, sends commands over **ESP-NOW** |
| `airbrake_servo_rx/` | the airbrake ESP32 (XIAO ESP32-C3) | receives the ESP-NOW commands and drives the servo; keyboard / Wi-Fi control still works |

**Important, read first**
* This replaces Altimeter Cloud's own firmware. Their firmware is not public, so its features (their app, cloud upload, their settings) are NOT copied;
  `mercury_custom` re-implements the usual altimeter functions itself. **Back up the original firmware first (step 2) so you can put it back.**
  Keep that backup file private (it is Altimeter Cloud's software); do not put it in a public repo.
* ESP-NOW only exists on Espressif chips (ESP32, -C3, -S3...). If step 1 shows a Raspberry Pi RP2040 or anything else, STOP and send the
  result: the link would have to use plain Wi-Fi instead, and the code changes.
* Nothing connected to the altimeter's output terminals (no e-matches / pyro charges, no servo) while testing.
* This is new, untested flight software. Ground-test it fully (step 6) before any flight, and fly it first with the airbrake locked closed.

## 0. Install (once)
1. Arduino IDE 2: https://www.arduino.cc/en/software
2. File > Preferences > "Additional boards manager URLs":
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
3. Boards Manager: install **esp32 by Espressif Systems**. No other libraries are needed.
4. Get these files: the whole `onshape/firmware` folder of the repo (Code > Download ZIP on GitHub, branch `claude/nice-maxwell-1lmh2h`, or the zip you were sent).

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

## 3. Run the probe
1. Open `mercury_probe/mercury_probe.ino`. Tools > Board: the generic board for your chip
   (**ESP32C3 Dev Module**, **ESP32S3 Dev Module** or **ESP32 Dev Module**); for C3/S3 also Tools > **USB CDC On Boot: Enabled**.
2. Upload, open the Serial Monitor at **115200**, press the reset button if nothing shows.
3. Copy everything between `MERCURY PROBE` and `END OF PROBE` and send it back. It shows lines like
   `SDA=GPIO8 SCL=GPIO9 -> 1 device(s)   0x77 BMP390 pressure`.

## 4. Set the board pins
In `mercury_custom/board_config.h` set `PIN_SDA` and `PIN_SCL` to the pressure-sensor line from the probe (and `PIN_LED` / `PIN_BUZZER`
if known; otherwise leave -1). Set `TARGET_APOGEE_M`. If the probe says MS5607 rather than MS5611, tell us (slightly different maths).

## 5. Flash
* Mercury: open `mercury_custom/mercury_custom.ino`, same board settings as step 3, Upload.
  Serial Monitor should print `pressure sensor: BMP390 OK` (or similar) and `ready`.
* Airbrake ESP32: open `airbrake_servo_rx/airbrake_servo_rx.ino`, Tools > Board **XIAO_ESP32C3**, USB CDC On Boot **Enabled**, Upload.
  Both files `airbrake_link.h` must be identical; change `AB_GROUP_KEY` in both to your own number so other teams' boards are ignored.

## 6. Ground test
1. Power both boards. On a phone join Wi-Fi **MERCURY-AB** (password `mercury123`), open **192.168.4.1**.
2. Press TEST OPEN / TEST CLOSE: the airbrake must move, and the page shows `"airbrake":100` / `0` coming back (the link works).
   Press END TEST afterwards (tests are refused while in flight).
3. Walk the airbrake board 30-50 m away and repeat: the link must still work through the rocket body.
4. Check `"h"` stays near 0 m on the table and rises a few metres if you climb stairs.
5. Serial commands on the Mercury: `o`/`c` test, `e` end test, `t300` target 300 m, `l` list logs, `d1` print log 1, `x` delete logs, `r` re-zero.

## 7. Bench test mode: airbrake opens at 2 m (debug)
For testing on the ground without a launch. It is always OFF after a reset, so it cannot be left on by accident.
1. Web page: press **BENCH TEST ON (opens at 2 m)** (or type `b` in the Serial Monitor). The current height becomes 0 m.
2. Lift the altimeter about 2 m (stairs, a ladder, a pole): at **2.0 m** the airbrake ESP32 opens; below **1.0 m** it closes again.
   Barometers wobble by 0.1-0.5 m, so give it a second at each height.
3. No room to climb? Type a height in **Simulate height** (or `h2.5` in the Serial Monitor) and the board acts as if it were there;
   **USE SENSOR** (or `h`) goes back to the real sensor.
4. Press **BENCH TEST OFF** (or `b` again) before flight. Each bench test is logged like a flight (`/flight_N.csv`).
The 2 m / 1 m values are `DBG_OPEN_M` / `DBG_CLOSE_M` at the bottom of `board_config.h`.

## How the airbrake decision works
After burnout (+1 s) and above 60 m: predicted apogee = height + speed^2 / (2 x 9.81) (no drag, so it errs high). Above target + 5 m: open;
below target: close; after apogee: closed. Settings are at the bottom of `board_config.h`. The ESP32 on the airbrake only obeys; if the radio
link drops it keeps the last position (change in `airbrake_servo_rx_main.cpp` if you want it to close instead).
