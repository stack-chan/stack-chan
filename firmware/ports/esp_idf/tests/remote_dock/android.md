# Android USB Dock acceptance

The Windows peer runs the firmware protocol in memory. Reproduce it from
`firmware/ports/esp_idf` with the three commands in [the USB audio package](../../../../packages/probes/usb_audio/README.md).
The additional interrupt case starts two 16 kHz streams, each with 320 PCM samples and
a different caption. Aborting the first clears its caption. Delivering that abort
again during the second preserves its caption and the second stream completes.
The historical Windows run is recorded in [PR #839](https://github.com/stack-chan/stack-chan/pull/839). The [device record](README.md) covers
Windows-to-board traffic, LCD subtitles and approval presentation.

## Android session to schedule

Allow 60 minutes including backup and restoration (estimate). Reserve COM12,
a USB-host-capable Android phone with a compatible Dock app, USB OTG data cable,
and an independent recorder. Record phone model, OS, app build, board identity,
firmware and MOD hashes. Arrange an offline Dock peer on the phone that can
originate PCM, capture microphone PCM, and emit approval and caption events.
Confirm this capability before booking; the vendored files are protocol vectors.
The session needs no hotspot, account, paid backend or neck movement.

1. Before writing, identify the assigned board and record the original MOD and
   generation. Save and hash factory, mod_a, mod_b, nvs, phy_init and voice_dict
   using that board's partition table. Keep the images privately with the operator.
2. Attach the phone as USB host, grant its USB permission, and record HELLO/ACK
   and negotiated capabilities. Send a fixed tone and Japanese two-line caption.
   Record the physical speaker at a fixed distance and film subtitle onset/clear.
   Save the source and captured audio, distance, gain, RMS, peak and dropouts.
3. Play a known speech phrase toward the robot microphone. Save the PCM received
   by the phone, stream ID, rate, length and a playback intelligibility observation.
4. Queue two harmless synthetic approvals. Open details, deny the first and
   accept the second by touch. Match each presented/decision ID to the phone log.
5. Interrupt audible playback, resume with a different phrase and caption, then
   disconnect/reconnect USB and repeat. Check the recorder for stale audio, the
   screen for stale captions and the phone for a new working stream.
6. Restore all six regions and compare readback hashes before boot. Boot the
   original MOD, confirm its generation, saved settings and dictionary. Retain
   the Android traces, measurements and restoration record on the assigned side.

### Which Android app to use

Use the upstream [android-local-voice project and build instructions](https://github.com/meganetaaan/stack-chan-dock/tree/ab30e10aec7ddc2531f9a860ce0accfd5cd0497a/apps/android-local-voice).
The upstream record includes a debug APK build and previous Motorola razr 50 ultra
tests. Installation on the available phone still needs confirmation. For a source
build, provide the Piper Plus AAR and run `./scripts/dev.sh ./gradlew :app:assembleDebug`
in that project. Stage Whisper, a local LLM, Piper voice and dictionary before the
session. The app should show CoreS3 USB connected with 16 kHz input and 24 kHz
output after USB permission. Use its local conversation and JSONL playback trace
for voice and subtitle checks. Interrupt via the session controls or USB disconnect;
the app documents no voice barge-in. Setup and model downloads are outside the
60-minute bench estimate.

The upstream [approval manager](https://github.com/meganetaaan/stack-chan-dock/tree/ab30e10aec7ddc2531f9a860ce0accfd5cd0497a/apps/codex-voice/src/approval)
belongs to the desktop CLI. An Android synthetic approval sender and deterministic
tone source are prerequisites for the corresponding steps above; their availability
in the stock Android app is unverified. If unavailable, record those cases as pending.
