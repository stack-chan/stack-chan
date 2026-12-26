# Live WebRTC on CoreS3

The standard host provides WebRTC to exchangeable MODs. In the ESP-IDF shell, run `python prepare.py` and `idf.py build` in `firmware/ports/esp_idf`. Preparation fetches the pinned Espressif peer. The voice component configures the CoreS3 codecs over the shared I²C bus and opens a 16 kHz duplex stream through LovyanHAL. The normal firmware setup and update bundles use this host. A host update preserves the installed MOD and the saved preferences.

Build the guest with `python tools/mod.py build ../../packages/examples/openai_live_webrtc/mod.cpp -o build/openai-live.scmod`, and install the resulting package through the usual MOD installer. Choose **OpenAI 会話** in the Drawer to start or stop. **マイクミュート** changes the input state after the server acknowledges the command. The local microphone stays gated while either mute operation is pending.

The production worker reads the existing `ai/token` preference and uses the source branch’s HTTPS Live sessions endpoint. The guest selects the model, voice, instructions, hosted Responses model and volume. The device handles the SDP, ordered `oai-events` channel, Opus encoding and decoding, and a single duplex CoreS3 audio lease. The optional wake-word entry is available in the source JS host when WakeNet is present. This C++ guest currently exposes the two manual entries.

The playback reference gates the microphone until the peer sends 500 ms of silent audio, matching the source host.

When the host has a configured Live credential, the Drawer also offers **ウェイクワード待機**. Enable it and say “Hi, Stack Chan” to start a conversation. Standby feeds 16 kHz mono microphone frames to WakeNet on the device. On a match, the MOD closes the local detector and releases its microphone before opening the network session. A completed session resumes standby if the toggle is still enabled. Stopping the session, a provider error, or pressing mute while listening disables standby. An unconfirmed microphone release blocks further sessions until the MOD is reloaded.

For the CoreS3 LAN fixture, pass `--wake-phrase PATH.wav` to play a fixed recording of the phrase through the PC speaker. The test expects a local detection before signaling starts. It also verifies the bidirectional media path after the handoff.

To enable the source MOD's optional `decisionsReactions` setting, build `packages/examples/openai_live_webrtc/decisions/mod.cpp`. The resulting MOD subscribes to transcript identifiers and correlated decision events. A matching decision can change the expression or request a 0.12-radian nod over two 180 ms movements. The temporary motion lease preserves the existing torque request.

MODs that need provider events can pass `sc_live_subscribed_options` to `live::open`. Set the trigger array as JSON and name up to four event types. Each of the twelve optional field selectors accepts a dot-separated object path. For an array, specify the first matching element through one or two string key/value pairs, then name the scalar field to return. The host copies only the selected strings, numbers, booleans and nulls. `live::nextEvent` returns them in selector order. A `present` value of zero means the queue is empty. If the eight-event queue or the text storage fills, the next read returns `SC_LIMIT` so the MOD can discard correlations that depended on lost events. Closing a session releases the subscription.

The native and guest tests run from the ESP-IDF shell.

```sh
cmake -S tests/installed_mod -B build/live-tests
cmake --build build/live-tests --target live_guest live_signaling
ctest --test-dir build/live-tests -R 'live-signaling-contract|package-live|live-drawer-guest' --output-on-failure
```

For an independent local DTLS/SRTP round trip, install `aiortc` and `aiohttp` into the test Python environment and run `python components/live_peer/tests/test_peer_fixture.py`. For a CoreS3 trial, build a separate host with `-DSTACKCHAN_LIVE_FIXTURE_URL=https://<LAN-IP>:8521/v1/live/sessions`, a trusted LAN test CA, the touch console and the servo driver set to `none`. This build uses an empty bearer and omits the saved-token lookup. Run `python tests/hil/live_webrtc_hil.py --help` for the endpoint, device and restore-image arguments. The fixture retains frame counts and signal levels. It discards microphone samples after measurement.
