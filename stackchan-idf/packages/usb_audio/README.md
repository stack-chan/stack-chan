# USB Audio Dock

This C++ MOD exposes the original Android dock's framed USB media protocol v2 over the CoreS3 USB Serial/JTAG connector. The PC or Android device starts either 16 kHz microphone capture or mono PCM16 playback at 8, 16 or 24 kHz. The peer negotiates the maximum frame length in HELLO and waits for speaker credit before sending samples. The host does not advertise captions, diagnostics, motion commands or status subscriptions.

Build and install from the stackchan-idf directory with the USB dock host firmware running.

```sh
python tools/mod.py build packages/usb_audio/mod.cpp -o build/packages/usb_audio.scmod
python tools/mod.py install build/packages/usb_audio.scmod --port COM12
python packages/usb_audio/verify.py --port COM12
```

Close any other serial monitor before verification. The MOD enters dock mode on startup. Tapping the face closes the dock and returns the serial console. Another tap reopens it. Verification checks HELLO, CRC recovery, speaker credit and completion at each rate, sequence rejection and one 20 ms microphone packet. Use an acoustic loopback recording to assess sound quality or latency separately.

The same exchange runs against the portable host component from the stackchan-idf directory.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror -Icomponents/usb_audio/include components/usb_audio/tests/peer.cpp components/usb_audio/usb_audio.cpp -o /tmp/sc-usb-peer
python3 packages/usb_audio/verify.py --peer /tmp/sc-usb-peer
```
