# WebSocket cheer-up MOD

Build from `stackchan-idf` with `python tools/mod.py build packages/cheerup_ws/mod.cpp -o cheerup-ws.scmod`. Use a wasm32 Clang with `#embed` support to include the five WAV recordings from the original example.

The default WebSocket endpoint is `ws://192.168.7.112:8080`. To change it, set the MOD string preference `cheerup.wsUrl`. The host starts Wi-Fi using its saved settings. On connection the MOD requests neck torque. Send a text message such as `{"yaw":0.3,"pitch":-0.2,"emotion":"happy","hooray":true}`. Every 200 ms the guest filters the pose and applies the expression. A rising `hooray` edge plays one cheer. Expression and sound also work when a servo is unavailable. Disconnecting releases torque and interrupts an active cheer.

Configure and build the CMake project in this directory, then run `ctest --output-on-failure` in its build directory. The test runs the installed-package bytes in wasm3 and drives them through a loopback WebSocket, including fragmented messages, clean and abrupt disconnects, and a reconnect. Motion and speaker calls in this test use a host fixture.
