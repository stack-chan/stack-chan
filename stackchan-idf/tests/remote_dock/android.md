# Android USB Dock acceptance

The Windows peer runs the firmware protocol in memory. Reproduce it from
`stackchan-idf` with the three commands in [the USB audio package](../../packages/usb_audio/README.md).
The additional interrupt case starts two 16 kHz streams, each with 320 PCM samples and
a different caption. Aborting the first clears its caption. Delivering that abort
again during the second preserves its caption and the second stream completes.
See [the Windows run](android-peer.log). The [device record](README.md) covers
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
