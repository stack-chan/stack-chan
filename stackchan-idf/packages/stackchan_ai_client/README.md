# Stack-chan AI Hub client

This independent MOD uses the existing Hub device authorization, configuration, control, and ensemble endpoints. The current ESP-IDF Host permits one WebSocket worker. The package can register and fetch configuration on this ABI. Ensemble playback requires the pending Host and SDK change for two workers.

## Build and run the PC checks

From `stackchan-idf`, use a wasm32-capable Clang and wasm-ld. The test also uses Node.js 22.15 or newer, Python 3, and the system libopus.

```sh
pkg=packages/stackchan_ai_client
python3 tools/mod.py build "$pkg/mod.cpp" "$pkg/transport.cpp" -o stackchan-ai-client.scmod
python3 tools/mod.py build "$pkg/mod.cpp" "$pkg/tests/transport.cpp" -o stackchan-ai-fixture.scmod
node "$pkg/tests/test.mjs" stackchan-ai-client.scmod stackchan-ai-fixture.scmod
```

The first package uses the public SDK. The second substitutes a second worker in the PC test host. Both enter through the exported MOD lifecycle and call the same registration, UI, control, and playback code. The in-process mock Hub issues synthetic credentials and one-use tickets. The speaker fixture checks the PCM of a 20 ms libopus frame and reports drain completion. These checks need no network or device.

## Register a dedicated test device

Set the text preferences `stackchanAI/baseUrl` to the trusted Hub HTTPS origin and `stackchanAI/hardwareId` to the stable device identity used for registration (for example, `stackchan:02:00:00:00:00:01` for a fixture). The guest requires these settings before launch. The current public SDK does not expose the device MAC.

Launch the production package, scan the displayed QR code, and approve the device at that Hub. The MOD saves the granted device ID and access token together with the origin and hardware ID. Tap the screen after configuration loads to see the default assigned agent ID. A restart with the same settings reuses the registration. A new origin or hardware identity requires a new registration.

The control channel requests a separate playback ticket for a downstream session. Playback matches each receipt to its session, turn, sequence, and delivery-attempt token. The device processes queued control and disconnect events after speaker drain before sending a played receipt. Duplex WebRTC conversations are outside this package.
