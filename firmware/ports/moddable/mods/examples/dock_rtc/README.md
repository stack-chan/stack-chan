# Dock RTC Host and Mod

Use the repository toolchain (Moddable 10.5.0 with firmware/ports/moddable/patches/moddable-10.5.0-xsl-key-budget.patch applied before building the Linux tools). Configure ESP-IDF and run npm run setup:webrtc in firmware. The Hub hardware trial used Moddable 10.5.0 and ESP-IDF 6.1. Recheck the device partition layout and Host compatibility for every new build.

    export PATH="$MODDABLE/build/bin/lin/release:$PATH"
    source "$IDF_PATH/export.sh"
    cd firmware/ports/moddable
    npm ci
    npm run build:m5stackchan_cores3 -- --mode=release --manifest host/app/manifest_dock_rtc.json

The final SDK configuration include overrides the board defaults. Compare the partition table with the device before flashing. The Host factory offset is 0x10000 and the xs archive offset is 0xfa0000 for the verified 16 MB CoreS3 layout.

Build the device-independent archive.

    STACKCHAN_DEVICE=m5stackchan_cores3 npm run mod:build -- mods/examples/dock_rtc/manifest.json --mode=release

## Pairing with Stack-chan Hub

Use the device credential issued by your Hub and the CA certificate that signs its HTTPS endpoint. Never provide a provider credential to the device. The configured hostname or IPv4 address must match the certificate SAN. The supplied CA supplements the SDK trust store. Ensure the device can set its clock before making HTTPS requests. If time synchronization fails, correct the network or clock and retry. Do not bypass certificate checks.

For the 16 MB layout above, verify the xs partition starts at 0xfa0000 and is exactly 0x40000 bytes. The last 4096 bytes are used temporarily for provisioning. Never use these addresses on another layout. Generate a private page from the same archive you will write. Use a fresh output filename.

    node mods/examples/dock_rtc/provision.mjs "$HUB_ORIGIN" "$DEVICE_TOKEN_FILE" "$CA_PEM" "$XSA" "$PRIVATE_PAGE"
    esptool --chip esp32s3 --port "$PORT" write-flash 0xfa0000 "$XSA" 0xfdf000 "$PRIVATE_PAGE"

Keep the page out of version control and remove it after successful provisioning. It contains a plaintext credential. The Mod verifies its archive boundaries, writes the pairing record to the dockHub/config preference, reads it back and erases the staging page. Future upgrades can replace only the archive.
### Rotate a credential or change the origin

USB provisioning replaces the saved pairing before Hub authentication. Keep the previous working configuration secure until the new pairing reaches PTT ready and completes a conversation. Then revoke the old token. If Hub rejects the replacement, provision a corrected page or restore the previous valid configuration over USB. There is no automatic fallback to an old credential.

### Transfer a device

Revoke all device tokens at the Hub first. Keep the device in USB download mode while you erase and verify the last 4096 bytes of the xs partition using the verified partition layout above, even if pairing never finished. Then identify the application NVS partition from the installed partition table. Erase that partition at flash level, including dockHub/config, wifi/ssid and wifi/password. This destroys all settings in that partition. Do not guess offsets or erase factory calibration partitions. Deleting individual preferences can leave old values in flash. Read back both erased regions and verify every byte is 0xff before rebooting. If the layout or erase verification is uncertain, do not transfer the device. A staged page can restore a cleared preference on boot. Remove local copies of the plaintext page. NVS persists across Mod replacement, so install only trusted Mods.

On each connection the Mod requests a session ticket from POST /device/v3/dock/conversation-bootstrap, then exchanges SDP at POST /device/v3/dock/live/sessions with the ticket. Both requests use HTTPS. Errors cause a new bootstrap attempt after teardown.

Run node mods/examples/dock_rtc/test-hub.mjs from firmware to verify pairing and ticket handling.

Host and Mod use saved WiFi settings. When the display shows Hold to talk, press and hold the on-screen button while speaking, then release. The firmware uses the existing ordered oai-events DataChannel with RTVI JSON, and gates the native audio lease before opening the peer. The native mute gate applies to PCM blocks, so a block overlapping a press can include samples from just before the press. The Dock also keeps up to 400 ms of received pre-roll. This is not a sample-accurate privacy boundary. The existing managed conversation mode uses a separate Mod.

## Playback-driven mouth

With the verified API 9 Host already installed, update only dock_rtc.xsa at 0xfa0000. The Mod retains gain 0.7 and moves the PTT button to the lower edge so it clears the mouth.

While the Mod runs, pauseFaceMotion suspends automatic face motion including breathing. The existing native audio lease publishes the delayed playback reference every 50 ms. Only output samples drive the mouth. The Mod quantizes opening to ten steps and requests immediate redraw when the step changes. Silence and disconnect close the mouth. Mod shutdown releases the automatic motion pause.

Run node mods/examples/dock_rtc/test-mod.mjs from the firmware directory for the simulated PTT and face test. On a device confirm the face remains steady during standby, the mouth stays closed during recording and thinking, opens with audible reply syllables, and closes in pauses and after playback.
