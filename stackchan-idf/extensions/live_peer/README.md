# Live WebRTC on CoreS3

The standard host provides WebRTC to exchangeable MODs. In the ESP-IDF shell, run `python prepare.py` and `idf.py build` in `stackchan-idf`. Preparation fetches the source branch’s pinned Espressif peer and applies the CoreS3 codec-power patch. The normal firmware setup and update bundles use this host. A host update preserves the installed MOD and the saved preferences.

Build the guest with `python tools/mod.py build packages/openai_live_webrtc/mod.cpp -o build/openai-live.scmod`, and install the resulting package through the usual MOD installer. Choose **OpenAI 会話** in the Drawer to start or stop. **マイクミュート** changes the input state after the server acknowledges the command. The local microphone stays gated while either mute operation is pending.

The production worker reads the existing `ai/token` preference and uses the source branch’s HTTPS Live sessions endpoint. The guest selects the model, voice, instructions, hosted Responses model and volume. The device handles the SDP, ordered `oai-events` channel, Opus encoding and decoding, and a single duplex CoreS3 audio lease. The optional wake-word entry is available in the source JS host when WakeNet is present. This C++ guest currently exposes the two manual entries.

The playback reference gates the microphone until the peer sends 500 ms of silent audio, matching the source host. The optional `decisionsReactions` expression and nod triggers are still pending.

The native and guest tests run from the ESP-IDF shell.

```sh
cmake -S tests/installed_mod -B build/live-tests
cmake --build build/live-tests --target live_guest live_signaling
ctest --test-dir build/live-tests -R 'live-signaling-contract|package-live|live-drawer-guest' --output-on-failure
```

For an independent local DTLS/SRTP round trip, install `aiortc` and `aiohttp` into the test Python environment and run `python extensions/live_peer/tests/test_peer_fixture.py`. For a CoreS3 trial, build a separate host with `-DSTACKCHAN_LIVE_FIXTURE_URL=https://<LAN-IP>:8521/v1/live/sessions`, a trusted LAN test CA, the touch console and the servo driver set to `none`. This build uses an empty bearer and omits the saved-token lookup. Run `python tests/live_webrtc_hil.py --help` for the endpoint, device and restore-image arguments. The fixture retains frame counts and signal levels. It discards microphone samples after measurement.
