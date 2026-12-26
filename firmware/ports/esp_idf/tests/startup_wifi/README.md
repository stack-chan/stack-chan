# Startup Wi-Fi on CoreS3

The standard MOD uses the stored station credentials and shows progress for up to three attempts, separated by 500 ms. Each attempt scans for the configured SSID up to three times. An established connection can proceed immediately. If the clock is unset, startup waits up to 15 seconds for the configured SNTP server. A failed attempt distinguishes an absent access point, connection failure and clock failure. On the recovery screen, Retry or button A starts a new group of attempts. Offline or button C continues this boot and keeps the stored credentials for the next boot.

The native test covers the retry intervals, connection and clock deadlines, and session ownership. The ordinary guest tests run under wasm3 and exercise the localized progress and recovery screens, replacement by another main screen, and the restart button after an injected network or behavior initialization error. From the installed MOD test build, run `ctest -R 'default-behavior|startup-wifi|startup-failure|startup-behavior' --output-on-failure`.

## Device exercise

In a separate checkout, apply `tests/startup_wifi/fixture.patch` from the repository root using its full repository-relative path. Build a host with the touch console enabled, the servo driver set to `none` and `CONFIG_STACKCHAN_BOOT_SNTP_SERVER` set to the Windows computer's LAN IPv4 address. The fixture injects three missing-access-point results in RAM after each reset. The retry group uses the real radio and the stored station configuration. The clock peer listens on UDP port 19123 so Windows Time can continue using its normal port.

Build the normal default-behavior package from the same source. From `firmware/ports/esp_idf`, run:

```sh
python ../../packages/examples/voice_path_check/tests/trial.py --port COM12 --check-wifi --table partition-table.bin \
  --original-host original.bin --original-mod original.scmod --host fixture.bin \
  --sdkconfig fixture.sdkconfig --package default-behavior.scmod -- \
  tests/startup_wifi/cores3.py --bind <pc-ip> --device <robot-ip>
```

The runner checks three progress updates, both touch targets and entry into the face and drawer. It selects Offline first, reboots, then selects Retry and requires a real connected station and a valid clock. The outer trial restores the original six flash regions and verifies the original ready slot.

When the saved access point is out of range, add `--check-saved-absent --windows-profile` to the inner command. The first boot retries the saved profile on the radio and checks all three failed attempts before selecting Offline. On the second boot the runner sends the currently connected Windows personal Wi-Fi profile through USB. The diagnostic host accepts it only on the recovery screen, holds it in RAM and clears it when the session closes. The runner checks the stored credential records before restoring the board. An optional outer `--nvs-parser-dir` points to ESP-IDF's `components/nvs_flash/nvs_partition_tool` to distinguish a change to the radio calibration record from a settings change.

For DHCP, pass the local subnet to `--device`. The Windows clock peer checks the requesting station's link-layer address against the identity read from the trial board before answering. Use the same current Windows LAN address for the fixture's SNTP setting and the runner's `--bind`.

On Windows, `--hotspot` replaces `--bind`, `--device` and `--windows-profile`. It uses a temporary 2.4 GHz access point, sends a one-run credential to the recovery screen and reads the hotspot interface address after startup. The diagnostic station uses its DHCP gateway for SNTP. The runner checks the station's identity before replying, and restores the previous hotspot configuration on exit.

## Comparison with the original display

The original Piu simulator at `c8fc50f1` and the C++ LVGL renderer each drew the same four states at 320 × 240. The table counts RGB565 pixels that differed out of 76,800. The C++ guest's `default_behavior_test default-behavior.scmod <existing-directory> <locale> --boot` command exports the widget trees for the comparison.

| Locale | Connecting (1/3) | Access point absent | Clock failure with hostname | Startup error |
| --- | ---: | ---: | ---: | ---: |
| Japanese | 0 | 0 | 0 | 0 |
| English | 0 | 0 | 0 | 0 |
| Simplified Chinese | 456 | 745 | 1,198 | 853 |

The C++ UI uses unscaled k8x12 glyphs and falls back for characters outside that font. The Piu Chinese UI selects StackchanCJK-12 first. The differences were within the Chinese text and button captions.

## CoreS3 measurements, 2026-12-01

The COM12 board completed three real attempts with its saved profile and returned to the same LCD image as the injected “access point not found” case. Offline opened the face and the drawer. A separate attempt with the current Windows profile exhausted all three retries without obtaining an address. Windows reported channel 44 on that network.

On a fresh boot the Retry action used the temporary Windows 2.4 GHz hotspot. The station obtained an address and synchronized its clock on the second attempt. The Windows clock peer answered one NTP request from the CoreS3 and rejected no other stations. The face and drawer opened, the hotspot stopped, and the saved Wi-Fi records matched their pre-trial values. The diagnostic host used the real station, DHCP and SNTP paths. Three simulated failures at the beginning of each boot made the recovery screen accessible.

The runner restored the factory application and slot A. The six read-back hashes for factory, A, B, NVS, PHY and the voice dictionary matched the original snapshot. The conversation MOD in slot B, generation 47, reached ready after the final reset.
