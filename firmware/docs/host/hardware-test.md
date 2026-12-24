# Run a hardware test plan

Run these commands from **firmware/**. Use Node.js and the repository's normal MOD installer setup (including `esptool` on PATH) on the same OS that can open your device's serial port. One report is for one device. Give the device clearance to move if any of the chosen MODs can control its servos.

1. Create a persistent folder outside the repository (build cleanup must not delete reports). Save a plan as `$HOME/stackchan-hardware/k151-plan.json`. It lists cases in the order they should run. Each has a unique `id` and an `instruction` describing what to check. Add `xsa` if that case first needs a prebuilt MOD. An `xsa` path is relative to the plan file. Use the installed host's Moddable SDK version as `sdk`.
2. Pick an unused report filename and run the plan. Before overwriting a MOD, the runner shows the archive and asks you to type the exact port. It uses the existing compatibility checks, writes only the device's `xs` partition, and verifies the write. It does not build, write the host, or back up or restore a MOD.
3. For each case, perform the displayed action and enter `p` (pass), `f` (fail), or `s` (skip), then enter a note if useful. A failed case does not hide the rest of the plan. Enter `q` to leave and reopen the same report later.

```json
{
  "sdk": "10.1.1",
  "cases": [
    {"id": "speaker", "instruction": "Play a sound from the face menu. Confirm it is audible from the device."},
    {"id": "jump", "xsa": "/absolute/path/to/mini_app_sample.xsa", "instruction": "Open JUMP and tap. Pass if the character jumps."}
  ]
}
```

```sh
npm run test:hardware -- run --plan "$HOME/stackchan-hardware/k151-plan.json" --report "$HOME/stackchan-hardware/k151-run.json" --port COM6
npm run test:hardware -- run --report "$HOME/stackchan-hardware/k151-run.json"
```

Use `/dev/ttyACM0` or your actual device path on Linux. To test another MOD, add another case with its archive and expected behavior. Cases without `xsa` check the existing device state; don't use them to claim a MOD was installed. The installer determines which SDK/XS versions it supports. An unsupported host is rejected, even when its version matches the plan.

## Drive the same plan from Codex or another script

Use `npm --silent` for JSON from `start`, `next`, and `status` without an npm banner. Run one command at a time. Inspect `next` before starting its case; `next: null` means all cases were recorded.

```sh
npm --silent run test:hardware -- start --plan "$HOME/stackchan-hardware/k151-plan.json" --report "$HOME/stackchan-hardware/k151-run.json" --port COM6
npm --silent run test:hardware -- next --report "$HOME/stackchan-hardware/k151-run.json"
npm --silent run test:hardware -- record --report "$HOME/stackchan-hardware/k151-run.json" --case speaker --result pass --note "Tone audible"
npm --silent run test:hardware -- next --report "$HOME/stackchan-hardware/k151-run.json"
npm --silent run test:hardware -- flash --report "$HOME/stackchan-hardware/k151-run.json" --case jump --confirm-port COM6
# Observe JUMP before recording a result.
npm --silent run test:hardware -- record --report "$HOME/stackchan-hardware/k151-run.json" --case jump --result pass
npm --silent run test:hardware -- status --report "$HOME/stackchan-hardware/k151-run.json"
```

Only pass `--confirm-port` after confirming the device and permission to overwrite. A verified flash proves the bytes were written, not that the display, touch, sound or motion worked. Use evidence you actually observed, or record `skip` with the reason. The JSON report stores each result, note and time, each archive's SHA-256, and the install outcome separately. `status` includes counts of pass, fail, skip and pending. `run` exits 1 if a finished run has a failed case, 0 if there were no failures (skips are still shown) and 2 when paused or when the command cannot proceed.

Do not run multiple test plans against the same device at once. Ctrl+C during installation interrupts the write; the report retains the attempted install, not a verified write or a test result. Inspect the device before using `flash --retry`. If an interruption or forced kill left a `.lock` beside the report, first check that no runner or esptool process is still using the device; only then remove that lock file and resume. Keep Wi-Fi passwords, keys and other secrets out of notes.
