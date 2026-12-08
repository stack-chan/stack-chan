# MediaPipe BLE receiver package

`mod/` is the browser-visible copy of `firmware/mods/examples/mediapipe_ble/`.
The MOD Gallery test requires the executable source files to stay byte-for-byte identical.

`mediapipe-ble-v1.2.1.xsa` targets XS 17.9 and is built with Moddable SDK 10.0.2 for the CoreS3 profile. Install an SDK 10.0-compatible host before using this archive.

Version 1.2.1 replaces an archive whose `mod` entry contained Codex Voice bytecode. The versioned artifact URL avoids reusing a cached copy of that archive.

To build for the current host, use the same Stack-chan checkout and Moddable SDK as that host, and run from `firmware/`:

```sh
npm run clean
npm run mod:build -- mods/examples/mediapipe_ble/manifest.json --mode=release
```

Use the emitted `dist/bin/esp32/release/mediapipe_ble/mediapipe_ble.xsa` with the matching host. Do not overwrite the already published 1.2.1 archive: it is for an older host.

## Verification boundary

The behavioral requirement is that selecting this package installs the MediaPipe receiver: on a compatible host it opens the MediaPipe BLE service and consumes tracking messages, rather than registering the Codex conversation UI.

The Web tests validate catalog/manifest parsing, archive compatibility and the consistency of the published source copy with the firmware example. They do not execute the shipped `.xsa` and do not establish the behavioral requirement above. A comparison showing that MediaPipe and Codex entry bytes differ would not establish it either.

When version 1.2.1 was published, its archive matched an independent build from the then-current source and SDK 10.0.2. The command above builds from current source instead, so its archive will not match 1.2.1. To verify a new distribution, compare it with an independent clean build of that distribution's exact source and SDK version. Byte equality demonstrates source-to-artifact consistency, not runtime behavior.

Operator acceptance of version 1.2.1 was reported on 2026-10-20. Individual scenarios and counts were not supplied, so this does not establish a complete device test matrix. For targeted verification: install only this MOD on a compatible host, restart, choose the `STK` device in the browser Bluetooth picker, and confirm the MediaPipe page reports `stackchan-mediapipe` after application-level discovery. Then verify a tracking message changes the intended face/motion state. A host reflash or full erase is not part of this check. Servo power can remain off for the BLE discovery check; motion acceptance is a separate operator check.
