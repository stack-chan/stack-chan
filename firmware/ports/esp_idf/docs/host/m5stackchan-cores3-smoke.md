# M5StackChan CoreS3 smoke check (C++ host)

This check validates the M5StackChan CoreS3 (`M5Base`) servo power rail, STS3032/SCS neck servos, and 12 RGB head LEDs using the C++ [`m5stackchan_smoke`](../../../../packages/examples/m5stackchan_smoke/mod.cpp) MOD. It requires no Wi-Fi credentials, API keys, or custom host manifest.

Keep the robot's head and neck clear of obstructions before starting the sequence.

## Hardware paths covered

At boot, [board.cpp](../../components/board/board.cpp) probes the PY32 I2C expander (`0x6f`) to identify `M5Base` vs. `TakaoBase` and disables servo power before handing control to the MOD:

- **Servo power & bus**: PY32 `P0` enables the servo rail with a 1,500 ms settle delay in [robot_io.cpp](../../components/robot_io/robot_io.cpp), driving SCS yaw (ID 1) and pitch (ID 2) servos over UART1 (`TX=GPIO6`, `RX=GPIO7`, 1 Mbps) on `M5Base`.
- **12 RGB head LEDs**: PY32 `P13` and registers `0x24` / `0x30` ([py32.cpp](../../components/board/py32.cpp)).

On a `TakaoBase` board (no PY32 expander), head LEDs are unavailable (`SC_UNAVAILABLE`), and with the default `CONFIG_STACKCHAN_SERVO_DRIVER="board"` in [Kconfig.projbuild](../../main/Kconfig.projbuild), [servo_drivers.cpp](../../components/robot_io/servo_drivers.cpp) selects `Driver::none` (no-op motion). The `TakaoBase` UART default (`GPIO2` / `GPIO1`) is used only when an explicit external serial driver (or `preferences`) is configured. Keep `CONFIG_STACKCHAN_SERVO_DRIVER` at `"board"` on `M5Base` to retain the auto-detected PY32/SCS profile.

## Build and install the smoke MOD

Ensure the CoreS3 C++ host is already installed on the device (see [host README](../../README.md) and [SDK README](../../../../sdk/README.md)). Then build and install `m5stackchan_smoke.scmod` from `firmware/`, replacing `PORT` with your serial port (for example `/dev/ttyACM0` on Linux or `COM6` on Windows):

```sh
cd firmware
python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o m5stackchan_smoke.scmod
python3 ports/esp_idf/tools/mod.py install m5stackchan_smoke.scmod --port PORT
```

`mod.py install` writes the package into the inactive `mod_a`/`mod_b` slot, resets the device, and waits for `mod-boot: ready slot=mod_[ab] generation=<N>` on USB Serial/JTAG before printing `Booted mod_a|mod_b, generation <N>.`.

## Running the check and expected behavior

Unlike the Moddable smoke MOD (which runs automatically at boot), the C++ `m5stackchan_smoke` MOD registers a Drawer button labeled **首・LEDの動作確認** (key `smoke`) and runs the sequence when tapped:

1. Open the Drawer from the top-right menu button and tap **首・LEDの動作確認**.
2. Verify the following timed sequence from [mod.cpp](../../../../packages/examples/m5stackchan_smoke/mod.cpp):
   - `+1.0 s`: Enables servo torque (turns on PY32 servo power and waits 1.5 s to settle) and moves to neutral (`yaw=0`, `pitch=0`, `0.5 s`).
   - `+1.2 s`: Small yaw/pitch check (`yaw=0.08 rad`, `pitch=-0.06 rad`, `0.5 s`).
   - `+1.2 s`: Returns to neutral (`yaw=0`, `pitch=0`, `0.5 s`).
   - `+0.5 s`: Releases servo torque/power and turns the 12 head LEDs steady dim red `(24, 0, 0)`. If any servo call fails, the MOD skips directly to this LED stage so LED hardware is still exercised.
   - `+1.2 s`: Blinks the 12 head LEDs green `(0, 24, 0)` at a 250 ms period.
   - `+2.4 s`: Runs the rainbow animation across the 12 head LEDs.
   - `+2.4 s`: Turns all LEDs off and retries releasing torque if an earlier `torqueOff` call failed (LEDs turning off does not by itself prove torque release succeeded; check physical free movement or `neck-hil` logs).

Tapping the button again while a run is active is ignored until the sequence finishes.

## Serial logs and optional hardware tracing

Because C++ MODs run as freestanding WebAssembly modules without `xsbug` / `trace()`, `m5stackchan_smoke` does not print per-step `[M5StackChan CoreS3 smoke]` text lines by default.

- **Standard build**: Serial output confirms board detection (`board: base=M5Base Si12T=... BMI270=... INA226=...`) and MOD startup (`mod-boot: ready slot=mod_... generation=...`).
- **Detailed servo/PY32 tracing**: Enable `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` and `CONFIG_STACKCHAN_TEST_NECK_TRACE=y` (in [Kconfig.projbuild](../../main/Kconfig.projbuild)) and rebuild the host with `idf.py build`. The host then logs `neck-hil` lines for PY32 power writes, servo `ping` / `probe-read`, torque enable/disable, and raw goal writes.

## Automation limitations and alternatives

The Moddable `npm run test:device` runner (`run-device-smoke.js`) and `xsbug` trace collector do not apply to the ESP-IDF C++ host.

- Use `mod.py install` to automate package flashing, flash verification, and boot-slot confirmation.
- For scripted bench runs without touching the screen, enable `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` and send `tap <x> <y>` lines over USB Serial/JTAG to open the Drawer and trigger the smoke button (see [hardware-test.md](hardware-test.md)).
- When finished, restore the default MOD by installing `default-behavior.scmod` via `mod.py install` or the SD card MOD manager ([sd-files.md](sd-files.md)).
