# Dock RTC Host and Mod

Use the repository toolchain (Moddable 10.5.0 with firmware/patches/moddable-10.5.0-xsl-key-budget.patch applied before building the Linux tools). Configure ESP-IDF and run npm run setup:webrtc in firmware. The hardware trial used Moddable 10.1.1 with the same key budget and ESP-IDF 6.1. Recheck the device partition layout and Host compatibility for every new build.

    export PATH="$MODDABLE/build/bin/lin/release:$PATH"
    source "$IDF_PATH/export.sh"
    cd firmware
    npm ci
    npm run build:m5stackchan_cores3 -- --mode=release --manifest host/app/manifest_dock_rtc.json

The final SDK configuration include overrides the board defaults. Compare the partition table with the device before flashing. The Host factory offset is 0x10000 and the xs archive offset is 0xfa0000 for the verified 16 MB CoreS3 layout.

Set the host, port and a short-lived LAN token only in a private build copy of mods/examples/dock_rtc/settings.js. Build with:

    STACKCHAN_DEVICE=m5stackchan_cores3 npm run mod:build -- mods/examples/dock_rtc/manifest.json --mode=release

Keep the resulting dock_rtc.xsa private. Its token is embedded. Restore the placeholder before sharing source. LAN signaling uses unencrypted HTTP POST /offer and requires a trusted network. A network observer can read and reuse the bearer token. Only test on an isolated network with trusted participants. Use a disposable device-only token and rotate it after the test. Do not use a production credential or expose this endpoint to the Internet. Host and Mod use saved WiFi settings. When the display shows Hold to talk, press and hold the on-screen button while speaking, then release. The firmware uses the existing ordered oai-events DataChannel with RTVI JSON, and gates the native audio lease before opening the peer. The native mute gate applies to PCM blocks, so a block overlapping a press can include samples from just before the press. The Dock also keeps up to 400 ms of received pre-roll. This is not a sample-accurate privacy boundary. The existing managed conversation mode uses a separate Mod.

## Playback-driven mouth

With the verified API 9 Host already installed, update only dock_rtc.xsa at 0xfa0000. Keep the pairing key in a private copy of settings.js during the build. Do not distribute the paired binary. The Mod retains gain 0.7 and moves the PTT button to the lower edge so it clears the mouth.

While the Mod runs, pauseFaceMotion suspends automatic face motion including breathing. The existing native audio lease publishes the delayed playback reference every 50 ms. Only output samples drive the mouth. The Mod quantizes opening to ten steps and requests immediate redraw when the step changes. Silence and disconnect close the mouth. Mod shutdown releases the automatic motion pause.

Run node mods/examples/dock_rtc/test-mod.mjs from the firmware directory for the simulated PTT and face test. On a device confirm the face remains steady during standby, the mouth stays closed during recording and thinking, opens with audible reply syllables, and closes in pauses and after playback.
