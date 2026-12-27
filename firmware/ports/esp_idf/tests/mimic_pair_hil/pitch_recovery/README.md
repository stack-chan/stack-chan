# COM12 pitch recovery feasibility diagnostic

The ESP32-S3 image reports INHIBITED once per boot. It has no board, servo power, UART, position, torque, network or MOD backend. Existing board state at boot is unknown. Do not use this image to stop a moving servo. There is no hardware trial procedure for this revision.

The PC fixture shares the one-pass decision sequence with the firmware. The only proposed goal is 637, the first tick above the owner's 636 software margin, starting from an independently verified 608. The owner's safe path statement covers 608 through 636. No measured clearance or stopping distance beyond 636 is available. Historical yaw 409 is context only.

## Reproduce offline

From this directory, run the native regression with assertions enabled. With ESP-IDF v5.5.2 exported, build only the app. Use a fresh build directory. No prepared upstream components or hardware are required.

```sh
c++ -std=c++17 -Wall -Wextra -Werror native_test.cpp -o /tmp/pitch-peer
/tmp/pitch-peer
idf.py -B /tmp/pitch-build -D SDKCONFIG=/tmp/pitch-build/sdkconfig app
sha256sum /tmp/pitch-build/pitch-recovery-diagnostic.bin
```

The mock records logical pitch transactions. Its time, speed and load limits are synthetic. It injects a lost reply after every operation, including one that has already enabled torque. Aborting that exchange leaves torque on in the peer. No protocol bytes or actual motor response are certified.

## Evidence needed before powered motion

* Identify the board and individual pitch actuator, model, mode, ID and byte order with drive physically inhibited. A port label or an ID response cannot establish axis identity or detect duplicate IDs. Isolate yaw drive throughout power-up and shutdown.
* Capture power, motor current and independent shaft position from before rail rise through reset and re-enable with a stale goal. The registers probe's first torque read follows a 1.5 s settle. It misses that interval. Verify torque-off staging causes no movement and that the new raw goal and limits read back before enabling drive.
* Establish fixture-specific conservative current/torque, speed, acceleration, load and maximum elapsed time and validate them under the expected gravity load. Verify actual starting position and trajectory, clearance through 637 including overshoot, stall response and final rest independently of servo feedback.
* An independent, normally inhibiting, time-limited drive disconnect must survive host/MCU hang, brownout, reset, bus loss and lost acknowledgements. Measure voltage/current at the actuator, including alternate feeds and stored energy. Removing power can release a gravity-loaded neck. Support or arrest the load and measure actual travel, stopping time and lack of restart. A PY32 write acknowledgment alone observes none of these.
* Any later hardware stage requires a per-device encrypted and verified backup of factory, mod_a, mod_b, nvs, phy_init and voice_dict. Restore and read back all six, verify the original active MOD slot and generation, retained Wi-Fi configuration and voice dictionary. The source partition table totals 7,360,512 bytes across those six regions; allow additional space for encryption, manifest and evidence and verify the device table before sizing.
