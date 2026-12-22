# Airbrake v3: Mercury V1 flight computer + XIAO servo board

Our own small firmware for the next launch. It does not reuse code from Final 1 or the stock Mercury firmware.

- **Mercury V1** (`mercury_fc/`) reads pressure (50 Hz) and acceleration (200 Hz), detects the flight phases and decides
  when to release the airbrake. It records every flight and runs the phone page.
- **XIAO ESP32-C3** (`xiao_airbrake/`) holds the latch servo. It releases when the Mercury says so, or on its own
  **backup timer** if the radio goes quiet after liftoff.
- **Flight brain** (`common/flight_core.h`) is plain C++. The same file runs on the Mercury and in the tests on a computer
  (`host_test/`), which replay our real Pnut flights 6, 7 and 8.

## Two modes, chosen per flight on the phone

| Mode | Releases when | Use it for |
|---|---|---|
| **TIMER** | a fixed time after liftoff (default **3.6 s**, which is what flight 8 did: −33 ft against flight 7) | repeating a known result |
| **PREDICT** | the moment "apogee if we release now" reaches your **target apogee** | hitting a target height |
| LOG ONLY | never; it only records | test flights, or flying without the servo board |

Both modes always wait until the motor has burned out, until at least 1.5 s after liftoff, and until the rocket is 100 ft
up (you can change these limits). If the target is higher than the rocket can reach, PREDICT never releases. If the
rocket is already too high at the earliest allowed moment, it releases at once; the log marks this as "already high at
earliest moment".

### How PREDICT works

- Drag model: `dv/dt = −g − k·v·|v|`. Coasting from height h at speed v reaches the apogee `h + ln(1 + k·v²/g) / (2k)`.
- In coast, a Kalman filter **learns this flight's k** from both the pressure and the accelerometer. Weathercocking shows
  up as a bigger k, which is what we want: flight 6 learned 5.3e-3 against 1.75e-3 on flight 7.
- With the fins open, it assumes k × **open multiplier** (default 4.5; the flight 8 data fits 3.5–6.4).
- After every flight that releases, the log reports the **measured multiplier** (`open_mult_measured`). Enter that number
  for the next flight. Most of the remaining error comes from this one number:

  | Simulated flights | Error |
  |---|---|
  | Multiplier unknown | about 4.7 m RMS |
  | Multiplier known | about 1.4 m RMS |

- **Real-data check:** we replayed flight 7 with the target set to flight 8's apogee. PREDICT chose to release at 3.85 s,
  the same moment flight 8 actually opened.

## Flashing (Chrome on a computer, no Arduino IDE needed)

1. Open https://espressif.github.io/esptool-js/ in Chrome and plug in the board with USB.
2. Click **Connect** and pick the port.
3. Click **Erase Flash** the first time on each board. This removes the old firmware's settings and files, so keep your
   stock Mercury backup.
4. Flash the file at address **0x0**:
   - Mercury: `mercury_fc/mercury_fc_MERCURY_V1_flash_at_0x0.bin`
   - XIAO: `xiao_airbrake/xiao_airbrake_XIAO_C3_flash_at_0x0.bin`
5. Press reset. The console at 115200 prints the board's MAC address.
   - The boards only listen to each other's MAC: `AB_FC_MAC` and `AB_SERVO_MAC` in `common/ab_link.h`. They are already
     set to our Mercury (9c:13:9e:d5:e2:f4) and our XIAO (58:8c:81:a9:7b:18).
   - If you swap a board, change the MAC and rebuild, or set it to all zeros to accept any board.

To build it yourself (Arduino IDE, esp32 core 3.x):

| Board | Arduino board | USB CDC On Boot | Partition Scheme |
|---|---|---|---|
| Mercury | "ESP32C6 Dev Module" | **Enabled** | **"No OTA (2MB APP/2MB SPIFFS)"** |
| XIAO | "XIAO_ESP32C3" | **Enabled** | default |

After editing anything in `common/`, run `tools/sync_common.sh`.

## Using it

**Phone:** join Wi-Fi **AIRBRAKE-FC** (password `airbrake123`). The page opens by itself, or go to http://192.168.4.1.

**Servo board (XIAO):**
- At power-up it goes to the locked angle (default 180°). If it was released before the reboot, it stays released until
  you press **Relock**.
- Change the angles under "Servo angles" on the page, or type `angles 180 110` in its Serial console.
- Serial commands: `s` (status), `release`, `relock`.

**Mercury LEDs:**

| LED | Meaning |
|---|---|
| blue | SAFE |
| blue/red blinking | SAFE, but no servo board heard |
| green blinking | ARMED |
| green/red blinking | ARMED, but the servo board is lost |
| white | in flight |
| purple | released |
| cyan blinking | landed |
| fast red | pressure sensor problem |

### Bench test, before every launch day

1. Power both boards. The page should show **Servo board LOCKED** with a signal around −40 to −70 dBm.
   - Repeat this with both boards inside the closed rocket and check the signal still shows.
2. Press **Test release**: the fins should release. Put them back and press **Relock**.
3. Choose the mode and settings, then press **Save settings**.
4. Press **Simulated flight**. This runs a pretend flight through the real code: liftoff 2 s later, then the servo really
   releases at the decided moment. Afterwards, download its CSV under Flights (marked SIM).
5. Press **Back to SAFE**, put the fins back and press **Relock**.

### On the pad

1. Choose the mode and settings, and press **Save settings** (only possible in SAFE).
2. Press **ARM**. Arming is refused, with the reason shown, if:
   - the pressure sensor is not working, or
   - in TIMER or PREDICT mode, the servo board is not heard or is already released.
3. The LED blinks green. The rocket can stay like this for a long time: the ground level follows the weather slowly.
   - Green/red blinking means the Mercury has lost the servo board: don't launch.
4. The phone Wi-Fi turns off 60 s after arming to save battery, and comes back after landing. The servo link stays on.
   - To get the page back on the pad (for example to disarm), hold the **BOOT** button for 2 s. That gives 3 minutes.
   - If you can't reach the button, switch the Mercury off and on: it comes back armed, with 60 s of Wi-Fi.
   - If the servo board goes quiet while Wi-Fi is off, the Wi-Fi comes back on by itself.
5. Walk away. Losing the phone or Wi-Fi changes nothing: the Mercury never disarms or stops recording because a link is
   lost.

### After landing

1. The page shows LANDED with the apogee, the release time, and the measured open multiplier.
2. Under Flights, download the **CSV**. The file is `airbrake_flight_N.csv` and has a `h_ft` column to compare with the Pnut.
3. Press **Back to SAFE**.

## What it does to stay safe

- **Launch** needs all three:
  - more than 33 ft above the pad, and
  - more than 10 m/s upward, and
  - more than 2.5 g on the accelerometer within the last 2 s (skipped if there is no accelerometer).

  Carrying the rocket up a hill while shaking it does not trigger a launch; neither does 10 minutes of pad noise with
  10 ft of weather drift. These cases are covered by the tests.
- **Pressure sensor dies:** a launch is still recognised from 0.3 s of continuous high g, and TIMER mode still releases.
- **No flash writes during the ascent:** they freeze this single-core chip. The flight is held in RAM (up to 2 minutes at
  50 Hz, plus the 2 s before liftoff). It is saved in pieces **after apogee**, so a power cut at landing (which happened to
  the Pnut on flight 8) still keeps the ascent.
- **Brown-out while armed:** the Mercury comes back armed with the saved ground level and finds the flight again. This is
  tested on flight 7 with a reboot 2.5 s into the flight.
- **The XIAO moves the servo first and saves to flash afterwards.** It obeys a release only while the Mercury reports
  COAST or DESCENT. Test and relock commands work only while the Mercury reports SAFE or LANDED, and each command runs once.
- **XIAO backup timer:** if the heartbeats stop, or the Mercury reboots, after a liftoff, the XIAO releases on its own clock.
  - TIMER mode: at the timer + 0.3 s.
  - PREDICT mode: at the "backup" time if you set one; it is off by default.

## Radio

- ESP-NOW on channel 1, broadcast. The Mercury sends 20 heartbeats per second; the XIAO sends 10 status messages per second.
- Every message carries a group number, a version number and a CRC-16. Each board ignores messages that are not from the
  other board's MAC.
- The release command goes out the moment it is decided and then repeats in every heartbeat.

## Tests on a computer

```bash
host_test/run_tests.sh
```

This needs only g++. It replays Pnut flights 6, 7 and 8 and runs 400 simulated flights with random drag, tilt, motor,
noise and pressure glitches. It also covers pad safety, a dead pressure sensor and a reboot in flight. It finishes with
"ALL TESTS PASSED". A second test runs the real XIAO code against fake hardware (release, relock, backup timer).

## Not yet tested on the real boards

Everything above is checked in software only. Before trusting it with a flight:

- Bench test the real Mercury + XIAO (steps above). Check that the Mercury finds its BMP581 and LSM6DSO32, that the LEDs
  light, and that the log downloads.
- Fly once in **LOG ONLY** or **TIMER** mode before relying on **PREDICT**. That flight also measures the open multiplier.

**Fallback if the Mercury cannot be made to work:** put a pressure sensor on the XIAO. The same `flight_core.h` runs
there unchanged.
