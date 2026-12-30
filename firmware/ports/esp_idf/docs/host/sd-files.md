# SD card MOD loading on CoreS3 (C++ host)

The CoreS3 C++ host uses ESP-IDF VFS FAT over SDSPI ([stackchan_sd_card.cpp](../../target/stackchan_sd_card.cpp)) solely to list and install read-only `.scmod` packages from `/sdcard/mods/`.

## Mount behavior and file rules

Unlike the Moddable host (which keeps `/sdcard` mounted for the rest of the boot), the C++ `sd_card::Card` RAII wrapper mounts `/sdcard` on demand for each `list()` or `read()` call and unmounts it immediately when the call completes:

- `esp_vfs_fat_mount_config_t` is zero-initialized with `max_files = 1` (`format_if_mount_failed` is `false`, so mount errors never format the card).
- A missing or unreadable card does not delay or block boot. Removing or inserting a card between MOD Manager opens works without rebooting (do not pull the card during an active list or install).
- `CONFIG_FATFS_LFN_HEAP=y` ([sdkconfig.defaults](../../sdkconfig.defaults)) enables long filenames up to the 70-byte limit.

Accepted files under `/sdcard/mods/`:

- Regular files (`DT_REG` / `S_ISREG`) directly in `/sdcard/mods/` (subdirectories are ignored).
- ASCII basenames matching `[A-Za-z0-9_-]+\.scmod`, **7 to 70 bytes** total (`SC_SD_MOD_NAME_MAX = 70` in [sd_mods_abi.h](../../../../abi/include/stackchan/sd_mods_abi.h)), with a lowercase `.scmod` suffix.
- Positive size up to the inactive MOD partition capacity (**512 KiB** for `mod_a` / `mod_b` in [partitions.csv](../../partitions.csv)). Files are read into a temporary PSRAM buffer in 4,096-byte chunks; short reads or unexpected trailing bytes fail with `Result::io`.

## Dual-slot validation and installation flow

When a MOD triggers `SdMods::install(name)` ([sd_mod_manager.cpp](../../target/sd_mod_manager.cpp), [mod_partitions.cpp](../../target/mod_partitions.cpp), [install_package.hpp](../../../../core/mod/install_package.hpp)):

1. `inspectArchive` ([package.cpp](../../../../core/mod/package.cpp)) validates the 20-byte `SCM1` header, exact file length, header CRC32, WebAssembly 1 magic (`\0asm\x01\0\0\0`), and payload CRC32 (`esp_rom_crc32_le`).
2. Both `mod_a` (data subtype `0x40`) and `mod_b` (data subtype `0x41`) headers are read; the active slot must still match the booted generation. The new generation is set to `max(slot_a, slot_b) + 1`.
3. The **inactive** slot is erased, the WASM payload is written and verified in 256-byte readback blocks, and the 20-byte `SCM1` header is written and verified **last** so a power loss mid-write never leaves a half-valid header or touches the active slot.
4. On success, the host calls `esp_restart()` to boot the new slot.

In `default_behavior` ([startup_menu.hpp](../../../../sdk/core/include/stackchan/startup/startup_menu.hpp)), open the SD MOD Manager either by tapping **Mods** during the 3-second boot splash or by pressing the **Power** button on the face screen (or on the startup failure screen).

> **Warning:** Do not install a MOD from the SD card at the same time as running `mod.py install` over USB. Both target the inactive slot, and `mod.py` aborts if it detects a concurrent slot change.

## Shared LCD and SD SPI bus (GPIO35)

On M5Stack CoreS3, the display (`CS=GPIO3`, `D/C=GPIO35`) and microSD slot (`CS=GPIO4`, `MISO=GPIO35`) share `SPI2_HOST` (`SCK=GPIO36`, `MOSI=GPIO37`):

- **Boot-time card setup** ([cores3.cpp](../../components/board/cores3.cpp), [cores3-shared-buses.patch](../../components/board/cores3-shared-buses.patch)): Before LovyanHAL initializes the LCD, `prepareSd()` pulls LCD CS (`GPIO3`) and SD CS (`GPIO4`) high, clocks 80 dummy bits at 400 kHz, and sends `CMD0` with SD CS low so any inserted card enters SPI mode cleanly before the display drives `GPIO35` as D/C.
- **Per-operation pin hand-off** (`Bus` guard in [stackchan_sd_card.cpp](../../target/stackchan_sd_card.cpp)):
  - All SD operations serialize under `cardMutex` and lock `board::spiBus()` (the same mutex used by `lcd::Frame` in [cores3_lcd.cpp](../../main/cores3_lcd.cpp)).
  - Around every mount, `opendir`/`readdir`/`closedir`, `stat`/`fopen`, 4 KiB `fread`, `fclose`, and unmount call, `Bus` routes `GPIO_NUM_35` to `FSPIQ_IN_IDX` and sets it to `GPIO_MODE_INPUT`.
  - Its destructor unconditionally switches `GPIO_NUM_35` back to `GPIO_MODE_OUTPUT` before releasing `board::spiBus()`, even on error paths, allowing LCD transfers to resume cleanly between 4 KiB read chunks.

## MOD API scope and unsupported operations

MODs can only list and install `.scmod` packages through `stackchan::SdMods` ([sd_mods.hpp](../../../../sdk/core/include/stackchan/sd_mods.hpp)):

- `SdMods::count()` — scans `/sdcard/mods/`, caches sorted valid filenames in [sd_mod_menu.hpp](../../../../runtime/sd_mod_menu.hpp), and returns the count.
- `SdMods::name(index, buffer, capacity)` — reads a cached filename by index.
- `SdMods::install(name)` — reads, validates, flashes to the inactive slot, and reboots.
- `SdMods::close()` — frees the cached filename list.

**Unsupported features and alternatives:**

- **No general-purpose SD file read/write API for MODs**: Unlike Moddable's `withSDCard` / ECMA-419 Files API, C++ MODs cannot open arbitrary files or save WAV recordings to `/sdcard`.
- **No card formatting or deletion**: The firmware never writes to, deletes from, or formats the SD card.
- **Custom host-side storage**: If you extend the C++ host firmware itself to read or write custom SD files, reuse the `board::spiBus()` + `GPIO_NUM_35` input/output guard pattern from [stackchan_sd_card.cpp](../../target/stackchan_sd_card.cpp) around every FAT/VFS call and keep individual SPI locks short so `renderTask` is not stalled.

## Verification

### Build and package checks (no hardware required)

From `firmware/ports/esp_idf`, confirm FATFS/SDSPI and the LovyanHAL shared-bus patch build cleanly:

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tests/host_components.py build
```

From `firmware/`, build a sample `.scmod` to place on a test card (and optionally run `python ../../sdk/tests/standalone.py build/dist` from `firmware/ports/esp_idf` to verify `SCM1` package generation and A/B slot logic):

```sh
cd firmware
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello_balloon.scmod
```

### Hardware checklist

1. Copy `hello_balloon.scmod` into `/mods/hello_balloon.scmod` on a FAT-formatted microSD card. Optionally add a corrupted file or a file larger than 512 KiB (for example `/mods/invalid.scmod`) and a non-`.scmod` file (ignored by listing).
2. Boot `default_behavior` with **no card inserted**, open the SD MOD Manager (splash **Mods** or **Power** button), and confirm a card-error message is shown and LCD rendering remains intact after closing.
3. Insert the card, reopen the SD MOD Manager, and confirm valid `.scmod` files are listed in alphabetical order while invalid names or non-`.scmod` files are skipped.
4. Select the corrupt or oversized `.scmod` and confirm it is rejected (`SC_INVALID` / `SC_LIMIT`) without rebooting or corrupting the active slot.
5. Select `hello_balloon.scmod`, confirm installation and automatic reboot (`mod-boot: ready` on serial), and verify normal LCD output throughout.
