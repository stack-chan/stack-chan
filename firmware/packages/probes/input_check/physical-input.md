# Physical input comparison

From the repository root run `node firmware/packages/probes/input_check/replay.mjs` with Node 24, Git (including source commit c8fc50f1) and g++ on PATH. The runner loads the original TypeScript recognizers from Git and feeds their samples and timestamps to the native IDF recognizers. On NucBox 11,975 synthetic samples produced 9,244 matching event records (tick, source, code and release tap metadata). The panel sweep uses all 63 × 63 nonzero channel pairs followed by release at 300 or 301 ms. Motion covers five reported poses, upright, zero acceleration and repeated shaking.

## On-site capture still required

The existing input_cores3.py checks polling, configuration and restart. Its guest discards callback data. Reserve a Si12T/BMI270 Stack-chan, a local operator, and a separately authorized capture port and firmware change window for both versions. Use a passive logging guest/host on each version with servo disabled, logging monotonic ticks, raw three-channel samples or accelerometer vectors, and delivered event fields. Keep original logs with board/base revision, firmware and guest SHA, sensor configuration and trial labels. No network is needed.

1. On each version start upright and untouched. Touch and release each head zone, then hold for over 300 ms. Stroke back to front and front to back, lifting between strokes. Record press, direction, release and tap metadata. A short stationary touch should carry tap on release.
2. Support the whole enclosure and hold forward, backward, left, right and upside down for at least three 100-ms polls per pose, returning upright between trials. Shake by hand for over one second and repeat after two seconds of rest. Log all events, including duplicates and unexpected events during rest.
3. For each trace, replay the same timestamped channel triplets and acceleration vectors through both recognizers and compare the ordered events. Also check the guest callbacks on each board against its own trace; retain missing events, extra events and direction reversals as failures. Human repetitions have different timestamps; compare event order between those trials.

## Capture configuration and offline replay

From the repository root, with Node 24, Git, g++ and wasm32 clang++/wasm-ld:

```sh
python firmware/ports/esp_idf/tools/mod.py build firmware/packages/probes/input_capture/mod.cpp -o input-capture.scmod
node firmware/packages/probes/input_capture/guest_test.mjs input-capture.scmod > guest.log
node firmware/packages/probes/input_check/replay.mjs guest.log press,forwardSwipe,release,fallenForward
node firmware/packages/probes/input_check/capture_test.mjs guest.log press,forwardSwipe,release,fallenForward
node firmware/packages/probes/input_capture/original_test.mjs > original.log
node firmware/packages/probes/input_check/replay.mjs original.log press,release,fallenForward
node firmware/packages/probes/input_check/capture_test.mjs original.log press,release,fallenForward
```

On PC the compiled Wasm guest received four callbacks from six mock samples. The patched original polling modules and capture MOD, run with simulated timers and drivers, produced three callbacks from eight samples. Removing the tap release callback caused replay to fail.

For an IDF host capture build, from `firmware/ports/esp_idf` in an ESP-IDF 5.5 shell:

```sh
python prepare.py
idf.py -B build/input-capture -DSDKCONFIG=build/input-capture/sdkconfig '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.beacon.defaults;../../packages/probes/input_capture/sdkconfig.defaults' build
```

Pair that host with input-capture.scmod. The standard configuration omits the recording code. In a separate original c8fc50f1 worktree apply `git apply /absolute/path/to/input_capture/original/samples.patch` and copy original/mod.js and original/manifest.json into firmware/mods/input-capture/. Build the original CoreS3 host with trace enabled and select this MOD. Install only in the assigned window with servos disabled. Each guest records for 60 seconds from startup. Begin upright and untouched and allow one quiet second before the end for event delivery.

Keep one complete console log per window. Run `node firmware/packages/probes/input_check/replay.mjs <log> <ordered-gestures>` against each. Panel samples carry tick and three channel intensities. BMI270 samples carry tick and IDF driver x/y/z in g, or the original driver's transformed acceleration in m/s². Replay applies the IDF z/x/y axis order and gravity conversion for historical raw g samples; current LovyanHAL capture logs canonical SI acceleration directly. Callback rows carry sample tick, source, code, tap flag, duration, movement, tap position, current position, intensity and callback tick (ms). Before recording, specify the expected gesture names for each operation in trial order (comma-separated, as above). Replay checks the complete sequence, both recognizers’ payloads, and that each callback follows its triggering sample in the log. The final timestamp is the observer clock. The accepted latency is 0–500 ms inclusive, a capture acceptance budget pending board validation. Sample ticks and callback input ticks use the low 32 bits. A 32-bit observer can wrap once within the capture window. If any observer tick exceeds UINT32_MAX, all observer ticks in the trial are interpreted as a single nonnegative full-width clock. Its first reading aligns the observer to the sample clock; later readings retain their epoch and must advance monotonically (equal readings are allowed).

A passing replay verifies the planned gestures and their delivery. The begin/end markers delimit the trial. If the end marker survives, loss of quiet samples after the last planned event can go undetected. Keep the original console recording for assessment of the physical trial. PC replay alone cannot establish full sample coverage or validate the sensor thresholds on a board.

## Separate SDK/board task for physical A/B/C

The [original runtime](https://github.com/stack-chan/stack-chan/blob/c8fc50f1/firmware/host/app/runtime-input.ts) wraps each supplied button and emits name, Boolean(read()) and ticks on change. The [Stack-chan CoreS3 manifest](https://github.com/stack-chan/stack-chan/blob/c8fc50f1/firmware/host/platforms/m5stackchan_cores3/manifest.json) sets virtualButton=false. In the inspected Moddable checkout (61c84af99c4f6b4ee191862fa1d07cb284caaf50), build/devices/esp32/targets/m5stack_cores3/setup-target.js creates A/B/C only under virtualButton. POWER has its own path. The IDF Device advertises POWER only for M5Base and TakaoBase, and input_check expects A/B/C unavailable on CoreS3.

Reserve a three-switch M5Stack Basic for the separate SDK/board task. Moddable's build/devices/esp32/targets/m5stack/host/provider.js maps A/B/C to GPIO 39/38/37. Establish the classic ESP32 target and connect board input to both runtimes. Verify availability, button identity and down/up on each physical switch, retaining event times and any cross-button events.
