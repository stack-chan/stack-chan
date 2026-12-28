# Hardware testing on CoreS3 (C++ host)

> **Availability note:** The Moddable `npm run test:hardware` JSON plan runner (which flashes `.xsa` archives to an `xs` partition) is **not supported** for the CoreS3 C++ host. On the ESP-IDF C++ port, hardware validation uses [firmware.py](../../tools/firmware.py) and [mod.py](../../tools/mod.py) with `.scmod` packages on dual `mod_a`/`mod_b` partitions, combined with built-in Kconfig serial diagnostics when scripted verification is needed.

## Prerequisites and safety

- **Flashing environment**: ESP-IDF 6.1 Python environment (with `esptool` and `pyserial`) on the OS that can open the device's USB Serial/JTAG port (for example `/dev/ttyACM0` on Linux or `COM6` on Windows).
- **MOD build environment**: Python 3.10+, wasm32-capable `clang++`, and matching `wasm-ld` (see [SDK README](../../../../sdk/README.md)).
- **Clearance and isolation**: Give the neck clearance to move before running servo-capable MODs (`default_behavior`, `m5stackchan_smoke`, `calibration`, `pose_sync`, `setup_rs30x`, `dynamixel`). Run only one flashing or serial tool per device at a time.
- **Keep logs outside build folders**: Store test records and prebuilt `.scmod` packages outside `firmware/ports/esp_idf/build/` so clean builds do not erase them. Keep Wi-Fi passwords, API keys, and tokens out of test notes.
- **Avoid concurrent SD swaps**: Do not install a MOD from the SD card while `mod.py install` is running; if slot contents change mid-install, `mod.py` aborts and asks you to reboot and retry.

## Prepare the host and test MODs

Provision a blank device or update an existing C++ host using `cores3-host.zip` (see [Building and flashing](../setup/flashing-firmware.md) and [host README](../../README.md)). The ZIP path depends on how you obtained it:

- **Locally packaged from this repository** (`firmware.py package` from `firmware/ports/esp_idf`): `ports/esp_idf/build/dist/cores3-host.zip` (when running from `firmware/`, or the `-o` path you passed).
- **Prebuilt CI release archive** (`cores3-host.zip` from `stack-chan-cores3-cpp` placed in `firmware/` or the extracted `mod-sdk.zip` directory): `cores3-host.zip`. Note that `mod-sdk.zip` includes `packages/examples/` but not `packages/default_behavior/`; if you only have the release archive, extract `default-behavior.scmod` from `cores3-host.zip` instead of building `packages/default_behavior/mod.cpp`.

From the repository root, move to `firmware/` once and run the following commands (substitute `cores3-host.zip` when using a downloaded release archive in the current directory):

```sh
cd firmware
# First-time provisioning (bootloader, partition table, host, voice dictionary, default MOD):
python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT

# Host-only update when partitions.csv already matches:
python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT
```

Still in `firmware/`, prebuild the `.scmod` test packages you plan to verify (store them in a persistent folder such as `$HOME/stackchan-hardware/`):

```sh
python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o "$HOME/stackchan-hardware/default.scmod"
python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$HOME/stackchan-hardware/smoke.scmod"
python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$HOME/stackchan-hardware/minigames.scmod"
```

## Run manual hardware checks

Install one `.scmod` at a time and observe actual device behavior. `mod.py install` writes only to the inactive `mod_a`/`mod_b` slot, verifies the flash bytes, resets the device, and waits for `mod-boot: ready slot=mod_[ab] generation=<N>`:

```sh
python3 ports/esp_idf/tools/mod.py install "$HOME/stackchan-hardware/default.scmod" --port PORT
```

A successful install confirms flash integrity and MOD startup, not physical audio, touch, display, or motion behavior. Record pass/fail/skip from direct observation:

| Package | What to check on the device |
| --- | --- |
| `default.scmod` ([behavior.hpp](../../../../packages/default_behavior/behavior.hpp)) | Boot splash and Settings (Wi-Fi, Volume, Language, Timezone); Drawer actions: **Play Sound** (tone), **Record and Play** (mic + speaker), **Speak** (local voice), **Camera** preview, **Servo** / **LED** toggles, **Face** / **Expression** / **Hands** / **Color Scheme** |
| `smoke.scmod` ([m5stackchan-cores3-smoke.md](m5stackchan-cores3-smoke.md)) | Drawer **首・LEDの動作確認**: PY32 servo rail, small yaw/pitch movement, red/green-blink/rainbow head LEDs, clean torque/LED release |
| `minigames.scmod` | Mini-app launcher -> **Jump** and **Catch**: touch responsiveness and canvas animation |
| `dock_bridge.scmod` ([android-usb-audio.md](android-usb-audio.md)) | USB-C connection to Android host: Drawer toggle / head swipe conversation control, mic/speaker, captions, badges, approvals |
| SD card switching ([sd-files.md](sd-files.md)) | Boot splash **Mods** or **Power** button -> list `/sdcard/mods/*.scmod`, reject corrupt/oversized file, install valid `.scmod`, confirm LCD works cleanly after SD access |
| Optional external hardware | `calibration`, `setup_rs30x`, `dynamixel`, `rfid`, `unit_temperature` (see [SDK sample list](../../../../sdk/README.md)) |

## Scripted and serial-assisted testing (optional Kconfig)

For automated or remote bench checks without a separate host test runner, build a diagnostic C++ host by enabling Kconfig options in [Kconfig.projbuild](../../main/Kconfig.projbuild) (`idf.py menuconfig` -> rebuild and flash):

- `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`: Accepts line-oriented commands on USB Serial/JTAG ([touch_console.hpp](../../main/touch_console.hpp), [stackchan_mod.cpp](../../main/stackchan_mod.cpp)):
  - `tap <x> <y>`, `down <x> <y>`, `move <x> <y>`, `up <x> <y>` (`0..319`, `0..239`): inject touch input.
  - `watch <x> <y>`: logs `ui-pixel` whenever the RGB565 value sent to the LCD at `(x, y)` changes.
  - `proof 0 0` / `panel 0 0`: logs `ui-proof`, `ui-panel`, `ui-heap`, and USB overlay CRCs (`usb-media`, `usb-caption`, `usb-approval`, `usb-task`).
  - `bench <0..5> 0`, `scrl <0..2> 0`, `edge <0..2> <y>`: frame-time, scroll, and Drawer slide telemetry (see [rendering-performance.md](rendering-performance.md)).
  - Enables `ui-lcd` screen/drawer transition logs and `ui-audio` playback statistics (`gain`, `submitted`, `output`, `underruns`).
- `CONFIG_STACKCHAN_TEST_NECK_TRACE=y` (requires touch console): Logs `neck-hil` PY32 power writes, servo `ping` / `probe-read`, torque changes, and raw position writes/reads.
- `CONFIG_STACKCHAN_TEST_INPUT_CAPTURE=y`: Logs `physical-input` raw Si12T touch-panel and BMI270 accelerometer samples.
- `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y`: Logs `voice-render` overlap frames and audio lease timing during playback.

Keep diagnostic flags disabled for normal user builds. When USB Audio Dock is active, it takes ownership of USB Serial/JTAG and temporarily pauses touch-console reads and ESP-IDF log output.

## Handling interruptions and recovery

- **Interrupted `mod.py install`**: Because `mod.py` writes only to the inactive `mod_a`/`mod_b` slot, interrupting a write (Ctrl+C or USB disconnect) leaves the previously active slot intact. Reboot the device, check the serial output for `mod-boot: ready`, and re-run `mod.py install`.
- **Both slots invalid**: The host logs `mod-boot: recovery A=<reason> B=<reason>` and shows a `USB recovery: install a MOD` balloon on screen. Run `mod.py install <valid>.scmod --port PORT` to recover.
- **Port lock errors**: `firmware.py` and `mod.py` serialize access per serial port using an OS-level lock file (`stackchan-port-<hash>.lock` in the system temp directory). If a lock error appears, verify no other `esptool`, `firmware.py`, `mod.py`, or serial monitor process is holding the port.
- **PC-side non-hardware checks**: From `firmware/ports/esp_idf`, run `python prepare.py` and `idf.py build` first, then run `python tests/host_components.py build` (checks `build/project_description.json`) and `python tests/avatar3d.py` (requires pinned ShapoGFX fetched by `prepare.py` and a C++20 `g++`). To also run `python ../../sdk/tests/standalone.py build/dist`, first export `build/dist/mod-sdk.zip` (`python tools/mod.py export-sdk -o build/dist/mod-sdk.zip`) and package `build/dist/cores3-host.zip` (`firmware.py package`).
