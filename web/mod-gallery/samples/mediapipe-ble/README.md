# MediaPipe BLE receiver package

`mod/` is the browser-visible copy of `firmware/ports/moddable/mods/examples/mediapipe_ble/`.
The MOD Gallery test requires the executable source files to stay byte-for-byte identical.

The Gallery deployment builds the CoreS3 archive from this firmware example for the current Host API.

To build for the current host, use the same Stack-chan checkout and Moddable SDK as that host, and run from `firmware/`:

```sh
npm run clean
npm run mod:build -- mods/examples/mediapipe_ble/manifest.json --mode=release
```

Use the emitted `dist/bin/esp32/release/mediapipe_ble/mediapipe_ble.xsa` with the matching host.

## Verification boundary

The behavioral requirement is that selecting this package installs the MediaPipe receiver: on a compatible host it opens the MediaPipe BLE service and consumes tracking messages, rather than registering the Codex conversation UI.

Web tests validate catalog parsing and compare the published source copy with the firmware example. Deployment CI validates the archive's XS and Host API versions. Receiver behavior requires a device check.

Operator acceptance of version 1.2.1 was reported on 2026-10-20. Individual scenarios and counts were not supplied, so this does not establish a complete device test matrix. For targeted verification: install only this MOD on a compatible host, restart, choose the `STK` device in the browser Bluetooth picker, and confirm the MediaPipe page reports `stackchan-mediapipe` after application-level discovery. Then verify a tracking message changes the intended face/motion state. A host reflash or full erase is not part of this check. Servo power can remain off for the BLE discovery check; motion acceptance is a separate operator check.
