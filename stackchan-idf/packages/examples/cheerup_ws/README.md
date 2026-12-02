# WebSocket cheer-up MOD

Build from `stackchan-idf` with `python tools/mod.py build packages/examples/cheerup_ws/mod.cpp -o cheerup-ws.scmod`. Use a wasm32 Clang with `#embed` support to include the five WAV recordings from the original example.

The default WebSocket endpoint is `ws://192.168.7.112:8080`. To change it, set the MOD string preference `cheerup.wsUrl`. The host starts Wi-Fi using its saved settings. On connection the MOD requests neck torque. Send a text message such as `{"yaw":0.3,"pitch":-0.2,"emotion":"happy","hooray":true}`. Every 200 ms the guest filters the pose and applies the expression. A rising `hooray` edge plays one cheer. Expression and sound also work when a servo is unavailable. Disconnecting releases torque and interrupts an active cheer.

Configure and build the CMake project in this directory, then run `ctest --output-on-failure` in its build directory. The test runs the installed-package bytes in wasm3 and drives them through a loopback WebSocket, including fragmented messages, clean and abrupt disconnects, and a reconnect. Motion and speaker calls in this test use a host fixture.

On December 1, 2026, one CoreS3 received fragmented text from a LAN WebSocket server, applied the filtered pose to a no-motion driver and presented the requested happy and angry faces on the LCD. The original one-block refill produced 13 mixer underruns in one complete cheer. Refilling against the 48 kHz output clock produced the following three complete cheers. Sound was measured at the mixer. No external microphone or physical servo participated.

| Trial | Source frames at 44.1 kHz | Output frames at 48 kHz | Peak Q15 | Underruns |
| --- | ---: | ---: | ---: | ---: |
| 1 | 27,648 | 30,094 | 310 | 0 |
| 2 | 55,296 | 60,187 | 221 | 0 |
| 3 | 55,296 | 60,187 | 221 | 0 |

The peer closed cleanly and reconnected, then broke the next connection during a cheer. Playback stopped and the next connection accepted a neutral expression. The original factory, both MOD slots, NVS, PHY and voice dictionary matched their pre-test contents after restoration. The board booted its original conversation MOD in slot B, generation 47.
