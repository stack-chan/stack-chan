# Hardware testing on CoreS3 (C++ host)

> **Availability note:** The Moddable `npm run test:hardware` JSON plan runner (which flashes `.xsa` archives to an `xs` partition) is **not supported** for the CoreS3 C++ host. On the ESP-IDF C++ port, hardware validation uses [firmware.py](../../tools/firmware.py) and [mod.py](../../tools/mod.py) with `.scmod` packages on dual `mod_a`/`mod_b` partitions, combined with built-in Kconfig serial diagnostics when scripted verification is needed.

## Prerequisites and safety

- **Flashing environment**: ESP-IDF 6.1 Python environment (with `esptool` and `pyserial`) on the OS that can open the device's USB Serial/JTAG port (for example `/dev/ttyACM0` on Linux or `COM6` on Windows).
- **MOD build environment**: Python 3.10+, wasm32-capable `clang++`, and matching `wasm-ld` (see [SDK README](../../../../sdk/README.md)).
- **Clearance and isolation**: Give the neck clearance to move before running servo-capable MODs (`default_behavior`, `m5stackchan_smoke`, `calibration`, `pose_sync`, `setup_rs30x`, `dynamixel`). Run only one flashing or serial tool per device at a time.
- **Keep logs outside build folders**: Store test records and prebuilt `.scmod` packages outside `firmware/ports/esp_idf/build/` so clean builds do not erase them. Keep Wi-Fi passwords, API keys, and tokens out of test notes.
- **Avoid concurrent SD swaps**: Do not install a MOD from the SD card while `mod.py install` is running; if slot contents change mid-install, `mod.py` aborts and asks you to reboot and retry.

## Prepare the host and test MODs

Provision a blank device or update an existing C++ host using `cores3-host.zip` (see [Building and flashing](../setup/flashing-firmware.md) and [host README](../../README.md)). Follow **one** of the two paths below depending on whether you are working from a full repository checkout or the prebuilt `stack-chan-cores3-cpp` release archive.

### From a full repository checkout (locally packaged host)

From the repository root, move to `firmware/` (substitute another path if you passed a different `-o` to `firmware.py package`):

```sh
cd firmware
```

Flash the host using **either** `setup` (blank or erased device: bootloader, partition table, host, voice dictionary, and default MOD) **or** `update` (existing C++ host whose `partitions.csv` already matches) — do not run both:

- First-time provisioning on a blank/erased device:
  ```sh
  python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
  ```
- Host-only update on an existing C++ host:
  ```sh
  python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT
  ```

Still in `firmware/`, create a fresh output directory outside `build/` (under `$HOME/stackchan-hardware/`) and prebuild the `.scmod` test packages inside a `set -e` subshell so any failure stops immediately without exiting your shell or reusing prior `.scmod` files. If this block fails, fix the error and do not proceed to `mod.py install`:

```sh
unset OUT_DIR
mkdir -p "$HOME/stackchan-hardware" && OUT_DIR="$(mktemp -d "$HOME/stackchan-hardware/run.XXXXXX")" && (
  set -e
  python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o "$OUT_DIR/default.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$OUT_DIR/smoke.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$OUT_DIR/minigames.scmod"
  printf 'Prepared MODs in %s\n' "$OUT_DIR"
)
```

### From prebuilt release archives (extracted `mod-sdk.zip` + `cores3-host.zip`)

Extract `mod-sdk.zip` from `stack-chan-cores3-cpp` and place `cores3-host.zip` in the extracted SDK root directory. Run all commands below directly from that extracted SDK root (**do not** run `cd firmware`).

Flash the host using **either** `setup` **or** `update` — do not run both:

- First-time provisioning on a blank/erased device:
  ```sh
  python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
  ```
- Host-only update on an existing C++ host:
  ```sh
  python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT
  ```

Because `mod-sdk.zip` includes `packages/examples/` but not `packages/default_behavior/`, create a fresh output directory under `$HOME/stackchan-hardware/` (so existing files are neither deleted nor reused), extract `default-behavior.scmod` from `cores3-host.zip` into it, build the example MODs, and then rename `default-behavior.scmod` to `default.scmod` inside a `set -e` subshell. If `unzip` is not installed or extraction or a build fails, the subshell stops without exiting your shell and leaves no `default.scmod` in `$OUT_DIR`; if this block fails, fix the error and do not proceed to `mod.py install`:

```sh
unset OUT_DIR
mkdir -p "$HOME/stackchan-hardware" && OUT_DIR="$(mktemp -d "$HOME/stackchan-hardware/run.XXXXXX")" && (
  set -e
  unzip -j cores3-host.zip default-behavior.scmod -d "$OUT_DIR"
  python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$OUT_DIR/smoke.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$OUT_DIR/minigames.scmod"
  mv "$OUT_DIR/default-behavior.scmod" "$OUT_DIR/default.scmod"
  printf 'Prepared MODs in %s\n' "$OUT_DIR"
)
```

## Run manual hardware checks

Only after the preparation block above completes without errors, stay in `firmware/` (or the extracted `mod-sdk.zip` root), install one `.scmod` at a time from `$OUT_DIR` (printed at the end of the block; substitute the directory path if you switched shells), and observe actual device behavior. `mod.py install` writes only to the inactive `mod_a`/`mod_b` slot, verifies the flash bytes, resets the device, and waits for `mod-boot: ready slot=mod_[ab] generation=<N>`:

```sh
python3 ports/esp_idf/tools/mod.py install "$OUT_DIR/default.scmod" --port PORT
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
- **PC-side non-hardware checks** (full repository checkout with ESP-IDF 6.1, `clang++`/`wasm-ld`, and C++20 `g++` for `avatar3d.py`): Build the host, verify component boundaries (`build/project_description.json`) and 3D avatar rendering (using pinned ShapoGFX fetched by `prepare.py`), then export `mod-sdk.zip`, build the default MOD, package `cores3-host.zip` (both `--default-mod` and `-o` are required), and run `standalone.py` against `build/dist`. Always run this block from the root of a full repository checkout inside a `set -e` subshell so a build failure stops immediately without packaging a stale `build/default.scmod` or proceeding to `standalone.py` (and without exiting your shell). (If you pass an extracted `stack-chan-cores3-cpp` artifact directory directly to `standalone.py` instead of building locally, use a full repository checkout at the same revision that produced the artifact.)

  ```sh
  (
    set -e
    cd firmware/ports/esp_idf
    python prepare.py
    idf.py build
    python tests/host_components.py build
    python tests/avatar3d.py
    python tools/mod.py export-sdk -o build/dist/mod-sdk.zip
    python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/default.scmod
    python tools/firmware.py package --default-mod build/default.scmod -o build/dist/cores3-host.zip
    python ../../sdk/tests/standalone.py build/dist
  )
  ```
