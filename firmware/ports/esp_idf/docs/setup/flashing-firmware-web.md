# Web Firmware Installer Compatibility and CLI Alternative

[日本語](./flashing-firmware-web_ja.md)

## Support status: Not supported

The [Stack-chan Web firmware installer](https://stack-chan.github.io/stack-chan/web/flash/) **does not support the CoreS3 C++ host**.

The browser installer only serves Moddable (JavaScript) firmware manifests (`M5Stack`, `M5Stack Core2`, `M5Stack CoreS3`, `M5StackChan CoreS3`, and `M5StopWatch`). If you want to use the browser installer with the Moddable port instead, see the [Moddable browser flashing guide](../../../moddable/docs/setup/flashing-firmware-web.md).

> [!WARNING]
> The CoreS3 C++ host uses a dedicated 16 MB partition layout ([`partitions.csv`](../../partitions.csv)) with `factory`, `mod_a`, `mod_b`, and `voice_dict` partitions. **Saved settings, Wi-Fi credentials, servo calibration values, and MODs are not automatically migrated** between Moddable (JavaScript), M5Stack factory firmware, and the C++ host in either direction. Flashing Moddable firmware from the browser overwrites the C++ host, and a Moddable device cannot be updated in place to the C++ host.

## Supported alternative without building from source

You can install or update the CoreS3 C++ host using prebuilt CI artifacts and [`tools/firmware.py`](../../tools/firmware.py), without installing ESP-IDF's full compiler toolchain.

### Prerequisites

- M5Stack CoreS3 / M5StackChan CoreS3 connected via a data-capable USB Type-C cable
- Python 3.10+ with `esptool` and `pyserial` installed (for example, the ESP-IDF 6.1 Python environment)
- Prebuilt `stack-chan-cores3-cpp` archive downloaded from the GitHub Actions workflow **CoreS3 C++ host**

### 1. Verify and extract the distribution archive

Keep `cores3-host.zip` zipped when passing it to `firmware.py` (see [`sdk/README.md`](../../../../sdk/README.md) (Japanese)):

```sh
sha256sum --check SHA256SUMS
unzip mod-sdk.zip -d stack-chan-sdk
cp cores3-host.zip stack-chan-sdk/
cd stack-chan-sdk
```

Replace `PORT` below with your serial port (such as `/dev/ttyACM0`, `/dev/cu.usbmodem*`, or `COM3`), and close any serial monitor before running commands.

### 2A. Existing C++ host: update host or restore the default MOD (no flash erase)

Use this path **only when the device already runs the CoreS3 C++ host** with the matching partition layout. It preserves C++ NVS settings and does **not** migrate settings from the Moddable (JavaScript) port.

- **Update the C++ host** (updates `factory` only; preserves C++ NVS settings, `voice_dict`, and MOD slots):

  ```sh
  python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT
  ```

  If `update` stops with `unexpected mod_a partition` (or another `unexpected <name> partition`, `invalid partition table`, `unexpected partition entry`, or `device and release partition layouts differ`), **do not erase flash** — check what firmware is installed on the device and confirm your recovery method before deciding whether to migrate.

- **Restore the default MOD within C++** (keeps C++ NVS settings; no flash erase): Extract only `default-behavior.scmod` from `cores3-host.zip` (leaving `cores3-host.zip` intact) and install it with [`tools/mod.py`](../../tools/mod.py):

  ```sh
  unzip -j cores3-host.zip default-behavior.scmod
  python3 ports/esp_idf/tools/mod.py install default-behavior.scmod --port PORT
  ```

### 2B. Blank or erased CoreS3: initial C++ setup (`setup`)

Writes the bootloader, partition table, `stack-chan-host.bin`, `default-behavior.scmod`, and `stackchan-ja.aqd`:

```sh
python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
```

- If `setup` stops with `MOD slots already provisioned; use update or mod.py install` or `existing voice dictionary differs`, **do not erase flash** — use step **2A** above (for an existing C++ host).
- If `setup` stops with `unexpected mod_a partition` (or another `unexpected <name> partition`, `invalid partition table`, `unexpected partition entry`, `device and release partition layouts differ`, or `unknown data at 0x...`), **do not erase flash**. First check what firmware is currently installed on the device and confirm how to restore it, and proceed to step **2C** only when you intentionally migrate.

### 2C. Migrating from Moddable (JavaScript) or factory firmware (full flash erase)

Use this path **only** when replacing an incompatible firmware (Moddable / JavaScript port or M5Stack factory firmware) with the C++ host.

> [!CAUTION]
> `erase-flash` permanently deletes the entire flash, including all NVS settings (Wi-Fi credentials, language, timezone, servo calibration) and installed MODs.
>
> **Settings and calibration values are not automatically migrated** from Moddable (JavaScript) or factory firmware to the C++ host. Before running `erase-flash`:
>
> 1. Record any values you need to re-enter later (Wi-Fi credentials, servo offsets/calibration, API tokens, etc.).
> 2. Confirm you have a way to restore your previous firmware if needed (see [Switching back to Moddable (JavaScript) or factory firmware](#switching-back-to-moddable-javascript-or-factory-firmware-full-flash-erase)).
> 3. Confirm you are in `stack-chan-sdk/` (from step 1) and that `cores3-host.zip` already exists there.
> 4. **If you do not have a clear recovery path or a ready `cores3-host.zip`, stop here and do not run `erase-flash`.**

1. Verify that `cores3-host.zip` exists in `stack-chan-sdk/` before erasing flash:

   ```sh
   ls -l cores3-host.zip
   ```

2. Erase flash:

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT erase-flash
   ```

3. From the same `stack-chan-sdk/` directory, run initial C++ setup:

   ```sh
   python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
   ```

4. After setup, re-enter Wi-Fi and other settings on CoreS3 (see [Device settings and Web Preferences](./setting-preferences-web.md)).

### 3. Verify installation

1. Confirm the CLI prints `Initial setup completed.` (for `setup`), `Updated host application.` (for `update`), or `Booted mod_a/mod_b, generation ...` (for `mod.py install`). `firmware.py` automatically runs `verify-flash` and resets the board.
2. Confirm CoreS3 shows the `Stack-chan[・＿・]` startup splash screen for 3 seconds and then boots into the Stack-chan face.
3. Optional serial check (115200 bps on `PORT`): look for `mod-boot: ready slot=mod_a generation=1` (or your active MOD slot and generation after `update` / `mod.py install`).

## Switching back to Moddable (JavaScript) or factory firmware (full flash erase)

> [!CAUTION]
> Returning to the Moddable (JavaScript) port or M5Stack factory firmware requires erasing the entire flash because the partition layouts are incompatible. **C++ settings, servo calibration values, and MODs are not migrated** and will be permanently erased. Record any needed values first, and stop if you do not have a clear plan to reconfigure the target firmware.

- **To switch back to the Moddable (JavaScript) port**: Open the [Web firmware installer](https://stack-chan.github.io/stack-chan/web/flash/), select **M5StackChan CoreS3** (or **M5Stack CoreS3**), and enable **Erase entire flash before installing** so the incompatible partition table is cleared cleanly.
- **To restore M5Stack factory firmware**: Use M5Burner following the official M5Stack CoreS3 / StackChan documentation.

## Next steps

- [Building and flashing host and MODs](./flashing-firmware.md)
- [Environment setup](./getting-started.md)
- [Device settings and Web Preferences over BLE](./setting-preferences-web.md)
- [Standalone C++ MOD SDK guide (Japanese)](../../../../sdk/README.md)
