# Building and Flashing Host and MODs

[日本語](./flashing-firmware_ja.md)

This guide covers host configuration, packaging and flashing the CoreS3 C++ host, installing WebAssembly MODs (`.scmod`), monitoring logs, restoring the default MOD within the C++ host, and migrating from Moddable (JavaScript) or factory firmware.

## Host, MOD, and partition architecture

The C++ port separates the firmware into a native ESP-IDF 6.1 **host** (`stack-chan-host.bin`) and a WebAssembly **MOD** (`.scmod`) executed inside a sandboxed `wasm3` interpreter (MOD ABI v1).

The host uses the custom 16 MB partition table in [`partitions.csv`](../../partitions.csv):

| Partition | Type / Subtype | Offset | Size | Role |
| --- | --- | --- | --- | --- |
| `nvs` | `data` / `nvs` | `0x9000` | 16 KB | Runtime preferences, Wi-Fi credentials, servo settings |
| `phy_init` | `data` / `phy` | `0xf000` | 4 KB | RF calibration data |
| `factory` | `app` / `factory` | `0x10000` | 4 MB | C++ host application (`stack-chan-host.bin`) |
| `mod_a` | `data` / `0x40` | auto | 512 KB | MOD slot A (`SCM1` header + CRC32 + generation + `.wasm`) |
| `mod_b` | `data` / `0x41` | auto | 512 KB | MOD slot B (A/B swap and automatic fallback) |
| `voice_dict` | `data` / `0x42` | auto | 2 MB | Built-in Japanese voice dictionary (`stackchan-ja.aqd`) |

> [!WARNING]
> This partition table is incompatible with the Moddable (JavaScript) port and M5Stack factory firmware. **Saved settings, Wi-Fi credentials, servo calibration values, and MODs are not automatically migrated** between Moddable (JavaScript) and the C++ host in either direction. You cannot update a Moddable device in place to the C++ host; [`tools/firmware.py`](../../tools/firmware.py) checks the partition table and stops if the layout does not match.

## Build-time host configuration

Instead of Moddable's `manifest_local.json`, host build options are managed through ESP-IDF Kconfig ([`main/Kconfig.projbuild`](../../main/Kconfig.projbuild)), `sdkconfig.defaults`, and CMake options in [`CMakeLists.txt`](../../CMakeLists.txt). By default, `CMakeLists.txt` loads [`sdkconfig.defaults`](../../sdkconfig.defaults), [`sdkconfig.beacon.defaults`](../../sdkconfig.beacon.defaults) (NimBLE BLE), and `components/live_peer/sdkconfig.defaults` (when WebRTC is enabled).

Run `idf.py menuconfig` inside `firmware/ports/esp_idf` (or place overrides in a local `sdkconfig.defaults` file without committing secrets), then rebuild and flash the host.

### Servo driver selection (`CONFIG_STACKCHAN_SERVO_DRIVER`)

The default value is `"board"`. At boot, `Board::begin()` probes the PY32 expander on CoreS3 to distinguish **M5Base** (M5StackChan CoreS3) from **TakaoBase** / bare CoreS3:

- **`board` (default)**: On M5Base, locks the driver to `m5stackchan` (PY32 servo power control, UART1 TX GPIO6 / RX GPIO7, manufacturer-recommended 5–85° pitch range and ±128° yaw range). On non-M5Base boards, servos are disabled (`none`).
- **`preferences`**: Reads the `driver.type` string from NVS at boot (falling back to the board default if unset). This also unlocks `driver.type` for BLE preference writes.
- **Explicit external drivers**: `m5stackchan`, `scservo`, `rs30x`, `dynamixel`, `pwm`, or `none`. External UART drivers default to UART1 TX6/RX7 on M5Base and TX2/RX1 on TakaoBase; PWM defaults to pan GPIO5 / tilt GPIO2. Pin assignments, IDs, offsets, and baudrate can be overridden via the `driver` NVS namespace (`port`, `transmit`, `receive`, `panId`, `tiltId`, `pwmPan`, `pwmTilt`, `offsetPan`, `offsetTilt`, `baudrate`, `timeoutMs`).

See [`components/robot_io/external-servos.md`](../../components/robot_io/external-servos.md) (Japanese) for full driver details. Note that external servo wiring, actual angles, and current limits are not yet hardware-verified on the C++ port.

### Time synchronization on an isolated network (`CONFIG_STACKCHAN_BOOT_SNTP_SERVER`)

During interactive startup (`default_behavior`), the host synchronizes the system clock via SNTP before reporting the network ready for TLS (skipped if the clock is already set).

- Default: `"pool.ntp.org"`.
- **LAN NTP server**: Set `CONFIG_STACKCHAN_BOOT_SNTP_SERVER` under **Stack-chan Wi-Fi** in `idf.py menuconfig` to your reachable LAN NTP hostname or IP address and allow UDP port 123.
- **No NTP server**: Set `CONFIG_STACKCHAN_BOOT_SNTP_SERVER` to an empty string (`""`) to complete startup as soon as the station receives an IP address.

If SNTP fails, the startup recovery screen displays the configured server with on-screen **Retry** and **Offline** buttons. Changing this option requires rebuilding and flashing the host.

### Fallback Wi-Fi credentials (`CONFIG_STACKCHAN_WIFI_SSID` / `CONFIG_STACKCHAN_WIFI_PASSWORD`)

Used only when no Wi-Fi credentials are saved in NVS (`stackchan_cfg` / `wifi`) and offline mode has not been explicitly selected. Because these values are compiled into the firmware binary, never commit local credentials. For normal setups, configure Wi-Fi on the device screen instead (see [Device settings and Web Preferences](./setting-preferences-web.md)).

### Optional CMake feature flags

- `-DSTACKCHAN_ENABLE_WEBRTC=OFF`: Excludes the `live_peer` WebRTC component and its `sdkconfig.defaults`.
- `-DSTACKCHAN_ENABLE_WAKENET=OFF`: Excludes `stackchan_wakenet` (removes the Node.js build dependency).

## Flashing the host firmware

Replace `PORT` with your CoreS3 serial device (for example `/dev/ttyACM0` on Linux, `/dev/cu.usbmodem*` on macOS, or `COMx` on Windows). Close any open serial monitor before flashing.

### Method A: Release bundle with `tools/firmware.py` (recommended)

`firmware.py` validates archive SHA-256 checksums, checks partition compatibility, writes the required flash regions in one `esptool` pass, and runs `verify-flash` automatically. Pass `cores3-host.zip` directly without extracting it.

#### 1. Obtain or package `cores3-host.zip`

Either download `cores3-host.zip` from the `stack-chan-cores3-cpp` GitHub Actions artifact, or build and package it locally from `firmware/ports/esp_idf`:

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/default.scmod
python tools/firmware.py package --default-mod build/default.scmod -o build/dist/cores3-host.zip
```

Local packaging writes the archive to `firmware/ports/esp_idf/build/dist/cores3-host.zip`. The `firmware.py` and `mod.py` commands below assume `firmware/` as the working directory and use the locally packaged path `ports/esp_idf/build/dist/cores3-host.zip`. If you downloaded `cores3-host.zip` into `firmware/` (or into the extracted `mod-sdk.zip` directory), substitute `cores3-host.zip` (or its actual path).

#### 2. Initial setup on a blank or erased CoreS3 (`setup`)

Move to `firmware/` (`cd ../..` after step 1; or run from the extracted `mod-sdk.zip` directory with `cores3-host.zip`) and run:

```sh
python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
```

`setup` writes the bootloader, partition table, `stack-chan-host.bin`, `default-behavior.scmod` into `mod_a` (generation `1`), and `stackchan-ja.aqd` into `voice_dict`, then verifies the written bytes and resets the device.

If `setup` refuses to write, check the exact error message before taking action:

- **`MOD slots already provisioned; use update or mod.py install`**: The device already runs the C++ host. **Do not erase flash.** Use `firmware.py update` below to update the host, or see [Restoring the default MOD within C++ (no flash erase)](#restoring-the-default-mod-within-c-no-flash-erase) / `tools/mod.py install` to replace the MOD while keeping C++ settings.
- **`existing voice dictionary differs from the release; setup will preserve it`**: `setup` stopped to protect existing data. **Do not erase flash.** Check what is on the device; to update an existing C++ host without overwriting `voice_dict` or settings, use `firmware.py update`.
- **`unexpected mod_a partition`** (or another `unexpected <name> partition`, `invalid partition table`, `unexpected partition entry`, `device and release partition layouts differ`, or `unknown data at 0x...`): Another firmware or partition layout (such as Moddable / JavaScript or M5Stack factory firmware) may be on the device. **Do not erase flash.** Check which firmware is currently installed and confirm how you will recover or restore it first; proceed to [Migrating from Moddable (JavaScript) or factory firmware (full flash erase)](#migrating-from-moddable-javascript-or-factory-firmware-full-flash-erase) only when you intentionally migrate.
- Expected output on success: `Initial setup completed.`

#### 3. Updating an existing C++ host (`update`)

When the device already has the matching C++ partition layout, run from `firmware/` (pass `cores3-host.zip` if using a downloaded archive in `firmware/` or the extracted `mod-sdk.zip` directory):

```sh
python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT
```

`update` writes only `stack-chan-host.bin` to the `factory` partition, preserving existing **C++ host** NVS preferences, `voice_dict`, and both MOD slots. It cannot migrate a Moddable (JavaScript) or factory device; if `update` stops with `unexpected mod_a partition`, `invalid partition table`, `device and release partition layouts differ`, or similar errors, **do not erase flash** — verify what firmware is installed and confirm your recovery method before deciding whether to migrate.

- Expected output on success: `Updated host application.`

### Method B: Direct development flash with `idf.py`

> [!WARNING]
> **Use only on a development board that is already erased or confirmed to use the same C++ partition layout ([`partitions.csv`](../../partitions.csv)).**
> Unlike [`tools/firmware.py`](../../tools/firmware.py), `idf.py flash` performs **no partition compatibility check** before writing. Because [`CMakeLists.txt`](../../CMakeLists.txt) registers `stackchan-ja.aqd` via `esptool_py_flash_to_partition`, `idf.py flash` immediately overwrites the bootloader, partition table, `stack-chan-host.bin`, and `voice_dict`. If the device runs Moddable (JavaScript) or factory firmware—or if its current layout is unconfirmed—do **not** run `idf.py flash`; use [Method A](#method-a-release-bundle-with-toolsfirmwarepy-recommended) or follow [Migrating from Moddable (JavaScript) or factory firmware (full flash erase)](#migrating-from-moddable-javascript-or-factory-firmware-full-flash-erase) instead.

On a verified development board, flash directly from `firmware/ports/esp_idf`:

```sh
idf.py -p PORT flash
```

> [!IMPORTANT]
> `idf.py flash` does **not** install a MOD into `mod_a` or `mod_b`. On a freshly erased board, the host enters USB recovery mode (`USB recovery: install a MOD`) until you install a `.scmod` package (such as `default_behavior`) with `tools/mod.py install`.

### Verify host startup

1. Open the serial monitor (`idf.py -p PORT monitor`) or observe the CoreS3 screen.
2. Confirm these log lines appear on boot:
   - `board: base=M5Base ...` (or `base=TakaoBase ...`)
   - `mod-boot: ready slot=mod_a generation=1` (example immediately after `firmware.py setup` on a blank/erased device; after `update` or later MOD installs, `slot` is the active `mod_a`/`mod_b` slot and `generation` is its current generation)
3. On the LCD, the `Stack-chan[・＿・]` splash screen appears for 3 seconds with **MODs** and **Settings** buttons, followed by Wi-Fi startup (if configured) and the Stack-chan face.
4. With [`default_behavior`](../../../../packages/default_behavior/mod.cpp) running:
   - Tap the face to reveal the top bar, then tap the top-right menu button to open the Drawer. To verify UI behavior safely without moving servos or playing audio, test on-screen items such as **Expression**, **Speech Bubble**, and **Color Scheme** (the Drawer also provides **Face**, **Hands**, **Look Around**, **Servo**, **Speak**, **Play Sound**, **Record and Play**, plus **Camera** and **LED** when supported by the board).
   - Pressing the physical Power button opens the SD card MOD manager.

## Building and installing MODs

### 1. Build a `.scmod` package

Run from `firmware/` (or the extracted `mod-sdk.zip` directory). The default standard is C++17; pass `--std c++20` for MODs that use `SceneBuilder` or other C++20 features (all bundled examples except `hello_balloon` use `--std c++20`):

```sh
# C++17 example
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod

# C++20 example
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
```

If `clang++` or `wasm-ld` is in a non-standard location, pass `--compiler /path/to/clang++` and/or `--linker /path/to/wasm-ld`.

### 2. Install over USB (`tools/mod.py install`)

```sh
python3 ports/esp_idf/tools/mod.py install hello.scmod --port PORT
```

What `install` does:

1. Reads `mod_a` and `mod_b` headers and resets the device to confirm the currently running slot from the `mod-boot: ready slot=... generation=...` serial record.
2. Holds the chip in ROM bootloader mode, re-verifies that no slot changed, writes the new package into the **inactive** slot with `generation = max + 1`, and runs `verify-flash`.
3. Resets the device and waits for the new slot and generation to report `mod-boot: ready`.

Expected output on success:

```text
Booted mod_b, generation 2.
```

> [!NOTE]
> Installing a MOD switches the active MOD while preserving C++ NVS settings, so configure Wi-Fi in `default_behavior` first before switching to another MOD. Do not switch MODs from the SD card while `mod.py install` is running. If `mod.py` detects a concurrent slot change and aborts, reboot the CoreS3 and retry.

### 3. Alternative: Install from an SD card

Copy `.scmod` files into `/mods/` on a FAT-formatted microSD card (filenames must use only ASCII letters, digits, `-`, and `_`, ending in `.scmod`, maximum 70 characters). With `default_behavior`, open **MODs** from the startup splash screen or press the Power button to select and install a `.scmod` into the inactive slot. See [CoreS3 SD files and shared GPIO35 guard](../host/sd-files.md) for SD card constraints.

### Automatic rollback and USB recovery

- If a newly installed MOD traps or returns an error during `SC_LAUNCH` or `SC_CONTEXT_CREATED`, the host logs `mod-boot: reject slot=...` and automatically falls back to the other valid slot.
- If neither slot contains a runnable MOD, the host logs `mod-boot: recovery A=... B=...` and displays `USB recovery: install a MOD` on screen. Install a valid `.scmod` via `tools/mod.py install` to recover.

## Debugging and logs

Moddable's `xsbug` and `xsdb` debuggers do not apply to the C++ host. Use ESP-IDF's serial monitor over CoreS3's built-in USB Serial/JTAG console (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`):

```sh
cd firmware/ports/esp_idf
idf.py -p PORT monitor
```

Press `Ctrl+]` to exit the monitor.

- **USB port sharing**: Close `idf.py monitor` before running `firmware.py`, `mod.py`, or USB Audio Dock sessions (`dock_bridge`) on the same port.
- **Optional diagnostic Kconfig flags** (in `main/Kconfig.projbuild`):
  - `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE`: Enables coordinate injection (`tap`, `down`, `move`, `up`, `watch`) over USB serial for UI testing.
  - `CONFIG_STACKCHAN_TEST_NECK_TRACE`: Logs servo power, torque, goal writes, and position reads.
  - `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER`: Logs LCD frame timing during audio playback.
- **Hardware-free checks**: Run `python tests/host_components.py build` and `python tests/avatar3d.py` after host changes.

## Restoring the default MOD within C++ (no flash erase)

This procedure applies **only to a device already running the CoreS3 C++ host**. It keeps C++ Wi-Fi and other NVS settings and does **not** erase flash (it cannot be used to migrate settings from the Moddable / JavaScript port).

- **From `cores3-host.zip` (no source build required)**: From `firmware/`, extract only `default-behavior.scmod` (leaving the ZIP intact) and install it with [`tools/mod.py`](../../tools/mod.py). If you downloaded `cores3-host.zip` into `firmware/` (or the extracted `mod-sdk.zip` directory), substitute `cores3-host.zip` for `ports/esp_idf/build/dist/cores3-host.zip`:

  ```sh
  unzip -j ports/esp_idf/build/dist/cores3-host.zip default-behavior.scmod
  python3 ports/esp_idf/tools/mod.py install default-behavior.scmod --port PORT
  ```

- **From a repository clone**: Build `packages/default_behavior/mod.cpp` (`python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o default-behavior.scmod`) and install it via `tools/mod.py install` (or copy it to `/mods/` on an SD card).

## Migrating from Moddable (JavaScript) or factory firmware (full flash erase)

Use full flash erase **only** when migrating a CoreS3 from an incompatible firmware (such as the Moddable / JavaScript port or M5Stack factory firmware) to the C++ host. Do not erase flash to resolve an already-provisioned C++ MOD slot or to restore the default C++ MOD.

> [!CAUTION]
> `erase-flash` permanently deletes the entire flash, including NVS preferences (Wi-Fi credentials, language, timezone, servo calibration), `voice_dict`, the host binary, and all installed MODs.
>
> **Settings and calibration values are not automatically migrated** from Moddable (JavaScript) or factory firmware to the C++ host (or back). Before running the command below:
>
> 1. Record any values you need to re-enter later (Wi-Fi credentials, servo offsets/calibration, API tokens, etc.).
> 2. Confirm you have a way to restore your previous firmware if needed (see [Switching back to Moddable (JavaScript) or factory firmware](./flashing-firmware-web.md#switching-back-to-moddable-javascript-or-factory-firmware-full-flash-erase)).
> 3. Confirm that `cores3-host.zip` already exists at the exact path you will flash from your current working directory (`firmware/` with `ports/esp_idf/build/dist/cores3-host.zip` for a local build, or `cores3-host.zip` if placed in `firmware/` / the extracted `mod-sdk.zip` directory).
> 4. **If you do not have a clear recovery path or a ready `cores3-host.zip`, stop here and do not run `erase-flash`.**

1. From `firmware/` (or the extracted `mod-sdk.zip` directory), verify that the release ZIP exists before erasing flash (substitute `cores3-host.zip` if using a downloaded archive in the current directory):

   ```sh
   ls -l ports/esp_idf/build/dist/cores3-host.zip
   ```

2. Erase the flash:

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT erase-flash
   ```

3. From the same working directory, run initial setup with the verified ZIP path:

   ```sh
   python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
   ```

4. Re-enter Wi-Fi and other settings on the device (see [Device settings and Web Preferences](./setting-preferences-web.md)).

## Next steps

- [Web firmware installer compatibility and CLI alternative](./flashing-firmware-web.md)
- [Standalone C++ MOD SDK and sample list (Japanese)](../../../../sdk/README.md)
- [Device settings and Web Preferences over BLE](./setting-preferences-web.md)
- [MOD implementation guide](../mod/implementation-guide.md)
- [MOD SDK and ABI reference](../mod/api.md)
- [Interactive hardware testing](../host/hardware-test.md)
