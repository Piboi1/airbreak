# Airbrake countdown timer (XIAO ESP32-C3 only)

Standalone firmware for the XIAO that drives the airbrake servo. No altimeter is needed.

## What it does
- The XIAO makes its own Wi-Fi network: **AIRBRAKE-TIMER**, password **airbrake123**.
- On your phone, join that network and open **http://192.168.4.1**.
- Choose a time (1–900 s) and press **Arm timer**, then OK. The countdown runs **on the XIAO**.
  Your phone can disconnect or walk out of range; the servo still releases when the time is up.
- The phone shows the board's countdown. If the phone loses Wi-Fi, it keeps showing an estimate.
- **Cancel timer** stops it (only while you are still connected).
- The release is one-way: the servo never moves back by itself. Press **Relock** (under
  "Servo test and angles") to reset after a test or a flight.

## Wiring
| Servo wire | XIAO |
|---|---|
| Signal (orange/yellow) | **D2 (GPIO4)** |
| +5 V (red) | 5V |
| GND (brown/black) | GND |

Put a 100–470 µF capacitor across the servo +5 V and GND, close to the servo.

## Default angles
Locked 180°, released 110° (pulse = 600 µs + 10 µs per degree). You can change them on the page;
they must be at least 20° apart. Always check the latch by hand after changing them.

## Flashing without the Arduino IDE (prebuilt file)
1. Chrome or Edge: open https://espressif.github.io/esptool-js/ , Connect, pick the XIAO port.
2. Flash Address `0x0`, file `airbrake_timer_XIAO_C3_flash_at_0x0.bin`, Program.
3. Tap RESET on the XIAO.

## Flashing (Arduino IDE)
1. Board package **esp32 by Espressif** (3.x). Board: **XIAO_ESP32C3**.
2. Open `airbrake_timer.ino` (the code is in `airbrake_timer_main.cpp` and `page.h`).
3. Upload. No extra libraries are needed.

## Things to know
- **The timer starts when you press OK, not at liftoff.** If the launch is held or delayed,
  cancel the timer before you lose Wi-Fi range, or the fins open on the pad or at the wrong time.
  Re-arm when the countdown restarts.
- **A restart cancels the timer.** If the XIAO loses power or resets mid-countdown, it comes back
  unarmed and the fins will not open. Secure the battery and connector.
- If it was released before a restart, it comes back RELEASED until you press Relock.
- Wi-Fi stays on the whole time (so you can cancel), which uses battery. Power on at the pad.
- The board answers the phone's "is there internet?" checks, so phones normally stay on its
  network. If yours still complains, tap "stay connected" or turn off mobile data.
- Change the network name, password or default angles at the top of `airbrake_timer_main.cpp`.
