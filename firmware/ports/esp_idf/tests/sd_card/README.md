# CoreS3 SD package access

The host lists regular files in the card's `/mods` directory. It accepts a stem of 1–64 ASCII letters, digits, underscores or hyphens followed by the lowercase extension `.scmod`. Listing and reading acquire the existing LCD SPI bus for each filesystem operation. The host opens the card on demand, disables automatic formatting and unmounts it after each operation.

The ordinary host configuration enables FAT long filenames. For a pre-existing ESP-IDF build, select heap-based long filenames in the FAT configuration and check that its generated `sdkconfig` contains `CONFIG_FATFS_LFN_HEAP=y`.

The Linux test uses a disposable directory. Build `sd_card_test` in the installed-MOD test build and run `ctest -R sd-card-read-only --output-on-failure`. It checks the longest allowed name, files spanning multiple reads, early exit from enumeration, directory filtering, missing files, traversal names and destination capacity.

On COM12, both mounts and scans of the existing card's `/mods` directory succeeded. Each scan found zero eligible packages. The LCD returned a nonzero frame CRC before each scan and after the second one. The Linux fixture verified the file-read success path with an 8,903-byte file and a 64-character stem. The physical test made no filesystem changes.

For the device probe, apply `firmware/ports/esp_idf/tests/sd_card/fixture.patch` in a disposable checkout and build a host with the touch console enabled and the servo driver set to `none`. The probe attempts to list the card twice and reads the first matching file if present. It logs result codes and byte counts. Run the following from `firmware/ports/esp_idf` on Windows with the original host image and MOD available for restoration.

```sh
python packages/examples/voice_path_check/tests/trial.py --port COM12 --table partition-table.bin \
  --original-host original.bin --original-mod original.scmod --host fixture.bin \
  --sdkconfig fixture.sdkconfig --package test.scmod -- tests/sd_card/cores3.py
```
