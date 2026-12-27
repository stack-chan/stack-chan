# Beacon advertiser and scanner

With ESP-IDF 5.5.2 for ESP32-S3, `idf.py build` enables NimBLE for a fresh
standard host. Both beacon MODs run on that host. For an existing build that
has Bluetooth disabled, enable Bluetooth and the NimBLE host in menuconfig,
or keep a copy of the current sdkconfig and regenerate it from the defaults.
For USB-driven touch tests also enable `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE`.

From `stackchan-idf`, run the packet and ownership tests and build each independent guest:

```sh
for test in beacon_packet beacon_lifecycle; do
  c++ -std=c++17 -pthread "tests/$test.cpp" -o "/tmp/$test" && "/tmp/$test" || exit 1
done
for mod in beacon_advertiser beacon_scanner; do
  python3 tools/mod.py build "packages/$mod/mod.cpp" -o "/tmp/$mod.scmod" || exit 1
  node "packages/$mod/test.mjs" "/tmp/$mod.scmod" || exit 1
done
```

The native build under `tests/installed_mod` also runs both guests under wasm3.
Build the `beacon_guests`, `beacon_packet`, `beacon_lifecycle` and `beacon_speech` targets, then
run `ctest -R beacon --output-on-failure` in the native build directory.

On each CoreS3, read its partition table, back up the current host and the MOD
slot to be replaced, and record the selected slot and generation. Write only the
host application and the inactive MOD slot. Install the advertiser on the sender
and the scanner on the receiver. The scanner starts when its MOD is selected.
On the advertiser, button A or the Hello Drawer action sends command 1. Button B
or Bye sends command 2. Both guests speak the Japanese greetings locally with
the SDK synthesizer. The original example's recorded audio assets are absent.

Run `python tests/hil/beacon_pair_cores3.py --sender COM6 --receiver COM12` with
both serial monitors closed. The script resets each board, taps Hello, Bye and
Hello, and compares the sequence numbers and commands with those actually read
by the receiver. Each two-second hold checks repeated advertisements give one
delivery. After rebooting the sender and receiver, the script checks three
seconds of radio silence, then checks that Bye starts a new sequence at 1.
The wasm3 test separately closes and reopens each guest on the same radio and
checks its subscriptions, pending messages and advertised sequence.
Listen at both speakers separately to check acoustic output. Restore
both original slots before installing the guests with their roles swapped.
Repeat with the port arguments reversed. Restore and verify
each original host and MOD slot and confirm its boot record.

On Windows, `tests/hil/beacon_roundtrip_cores3.py` automates both directions and
checks the playback counters for every greeting. The bundle directory contains
`host.bin`, the matching `sdkconfig` and `partition-table.bin`, and the
independently built `beacon_advertiser.scmod` and `beacon_scanner.scmod`.

```powershell
python tests/hil/beacon_roundtrip_cores3.py --first COM12 --second COM6 --bundle $bundle --backup $newBackup
```

Choose a new backup directory outside the checkout. Both boards are backed up
with Windows DPAPI before installation. When the roles swap, each device keeps
its original active slot untouched. The script restores both devices on exit,
checks the six flash regions and waits for the original MOD at its original
generation. To resume recovery after interruption, supply the same ports and
backup path with `--restore`. The mixer counters measure digital playback on
each device. An acoustic measurement requires a microphone or a listener.

### CoreS3 results, 2026-12-01

The COM6 advertiser and COM12 scanner ran the independently packaged guests on
the same ESP-IDF 5.5.2 host with NimBLE and the USB touch console enabled.
The test host used the `none` servo driver and disabled Wi-Fi NVS writes and
PHY calibration storage. The UI selected Hello, Bye and Hello. COM12 received
the respective major/minor pairs (1, 1), (2, 2) and (3, 1). No pair repeated
during its two-second observation window. After both devices restarted, the
scanner observed three seconds of silence, then received Bye as (1, 2).

| COM6 Drawer action | COM6 published (major, minor) | COM12 received (major, minor) | Additional deliveries in the next 2 s |
| --- | --- | --- | ---: |
| Hello | (1, 1) | (1, 1) | 0 |
| Bye | (2, 2) | (2, 2) | 0 |
| Hello | (3, 1) | (3, 1) | 0 |
| Bye after both devices rebooted | (1, 2) | (1, 2) | 0 |

Both devices booted their original mod_b slots after restoration. COM6 resumed
the standard MOD at generation 12 and COM12 resumed the conversation MOD at
generation 47. For each device the host, both MOD slots, NVS, PHY and voice
dictionary matched their original SHA-256 values. The PC tests verified the
local speech requests. This hardware run covered COM6-to-COM12 radio delivery
and did not measure acoustic output or the reverse direction.

The pair runner records publication, reception and mixer statistics separately.
A receiver packet log confirms radio reception only. The mixer reports device-wide
counters and cannot identify a specific guest call to `ctx.audio.say()`. With audio
checks enabled, the runner observes two more seconds after finding both kinds of
evidence. Multiple mixer reports within the observation are ambiguous and fail the
check. Acoustic confirmation still requires a listener or an independent recording.

The native CTest `beacon-speech` loads the packaged scanner and delivers one
identified packet per trial. Its SC_SAY handler runs the host formant synthesizer
and counts that call's PCM with PlaybackMeter. The PC audio runtime can refuse
the lease, accept samples without reporting output, or feed the PCM to the meter.
The last case measures a simulated mixer callback, without I2S or a speaker.
Build target `beacon_speech` in the configured installed_mod native build and run
`ctest --test-dir <build> -R '^beacon-speech$' -V` to see the three records.
