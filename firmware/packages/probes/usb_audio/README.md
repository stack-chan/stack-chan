# USB Audio Dock

This C++ MOD exposes the original Android dock's framed USB media protocol v2 over the CoreS3 USB Serial/JTAG connector. The PC or Android device starts either 16 kHz microphone capture or mono PCM16 playback at 8, 16 or 24 kHz. The peer negotiates the maximum frame length in HELLO and waits for speaker credit before sending samples.

The host accepts sentence captions (`SPEAKER_TEXT`, control 37) for the current speaker stream. A caption appears when the host accepts the following PCM. The balloon keeps the last two lines and closes on speaker end, abort or disconnect. A caption can contain up to 1,024 bytes of UTF-8. The host can queue 16 captions between PCM writes and returns error 8 if the queue is full.

A `STATUS` control (48) carries a single byte with stream ID and sample rate both zero. Values 0 through 5 select idle, recognizing, speaking, listening, connecting and error. During speaker playback the face shows a muted microphone and the mouth follows pre-gain PCM in tenths. A remote conversation MOD receives status changes through the existing remote session. A matching conversation result still acknowledges its start or stop request.

Build and install from the stackchan-idf directory with the USB dock host firmware running.

```sh
python tools/mod.py build packages/probes/usb_audio/mod.cpp -o build/packages/probes/usb_audio.scmod
python tools/mod.py install build/packages/probes/usb_audio.scmod --port COM12
python packages/probes/usb_audio/verify.py --port COM12
```

Close any other serial monitor before verification. The MOD enters dock mode on startup. Tapping the face closes the dock and returns the serial console. Another tap reopens it. Verification checks HELLO, CRC recovery, speaker credit and completion at each rate, sequence rejection and one 20 ms microphone packet. Use an acoustic loopback recording to assess sound quality or latency separately.

The same exchange runs against the portable host component from the stackchan-idf directory.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Icomponents/usb_audio/include components/usb_audio/tests/peer.cpp components/usb_audio/usb_audio.cpp -o /tmp/sc-usb-peer
python3 packages/probes/usb_audio/verify.py --peer /tmp/sc-usb-peer
node --experimental-transform-types components/usb_audio/tests/events.mjs /tmp/sc-usb-peer
```

## USB touch console on COM6

On 2026-11-30, a stock M5StackChan on COM6 reported an ESP32-S3 revision 0.2, 16 MB of flash and a 320 × 240 LCD. The board driver detected the M5 base. With the touch console enabled, installing the USB Serial/JTAG interrupt driver on the first console read repeatedly triggered an interrupt watchdog after the first LCD frame, before the MOD reported ready. The console now polls the receive FIFO until a driver is installed. Opening the audio dock still installs the driver on demand.

With the polling host, `python tests/hil/timeline_cores3.py --port COM6` passed with the `timeline_motion` MOD. The test compared each transferred Drawer edge with the 180 ms quadratic ease-out curve, using the first LCD transfer completion as time zero.

| Drawer operation | First to last LCD completion | Max edge error |
| --- | ---: | ---: |
| Open | 190.316 ms | 0.37 px |
| Close | 178.249 ms | 1.60 px |
| Reopen during close | 180.585 ms | 0.50 px |

The longest interval between Drawer frames was 50.237 ms. After installing the standalone JUMP MOD in slot B, generation 2, USB touch commands launched it from the app list. During the jump, LCD pixel (64, 151) changed from `f79b` to `6312`, and (64, 206) changed from `6312` to `f79b` and back on landing. Back returned to the face. Launching JUMP and returning to the face succeeded a second time. These COM6 measurements cover the touch console. Audio dock protocol verification uses the separate procedure above.

The polling host image used for the COM6 measurements had SHA-256 `a0dd74e3c25ad125104e9b3a4651c6e9020748ff956932b513654ac79b2e5d18`.
