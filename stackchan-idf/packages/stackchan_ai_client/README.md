# Stack-chan AI Hub client

This independent MOD uses the existing Hub device authorization, configuration, control, and ensemble endpoints. It requires the addressed WebSocket connections introduced in [SDK PR #853](https://github.com/stack-chan/stack-chan/pull/853) at `0ca308d042044bb89eabcd6911d37da2c9f69d17`. Integrate the SDK first.

## Build and run the PC checks

From `stackchan-idf`, use a wasm32-capable Clang and wasm-ld. The test also uses Node.js 22.15 or newer, Python 3, and the system libopus.

```sh
pkg=packages/stackchan_ai_client
python3 tools/mod.py build "$pkg/mod.cpp" "$pkg/transport.cpp" -o stackchan-ai-client.scmod
node "$pkg/tests/test.mjs" stackchan-ai-client.scmod
```

The test loads the production package and drives its exported lifecycle. The mock Host routes the public SDK calls by connection ID. The in-process Hub issues synthetic credentials and one-use tickets. The speaker fixture checks decoded PCM and reports drain completion. These checks need no network or device.

To run the registration regression with the firmware loader and patched wasm3, prepare the native dependencies and run the following commands from `stackchan-idf`. Both checks use the package produced by the CTest fixture.

```sh
python3 prepare.py
cmake -S tests/installed_mod -B build/native
cmake --build build/native --target registration_qr_test ai_client_wasm3 --parallel
ctest --test-dir build/native -R "^(registration-qr|ai-client-wasm3)$" --output-on-failure
node packages/stackchan_ai_client/tests/test.mjs build/native/stackchan-ai-client.scmod
```

The registration fixture checks 48-byte and 255-byte activation URIs, requiring four sprites and one main-screen submission within the firmware event gas budget. To inspect the submitted images, run `build/native/registration_qr_test build/native/stackchan-ai-client.scmod build/native/qr-`. This writes `qr-48.pgm` and `qr-255.pgm` under `build/native`. The full wasm3 fixture drives the same simulated Hub and audio ports at the timer cadence requested by the guest. It uses the production JSON selector and the production loader’s per-event gas limit. The playback fixture fails the first ACK send after drain and retries both the end message and the entire delivery on a fresh connection.

## Register a dedicated test device

Set the text preferences `stackchanAI/baseUrl` to the trusted Hub HTTPS origin and `stackchanAI/hardwareId` to the stable device identity used for registration (for example, `stackchan:02:00:00:00:00:01` for a fixture). The guest requires these settings before launch. The current public SDK does not expose the device MAC.

Launch the production package, scan the displayed QR code, and approve the device at that Hub. The MOD saves the granted device ID and access token together with the origin and hardware ID. Tap the screen after configuration loads to see the default assigned agent ID. A restart with the same settings reuses the registration. A new origin or hardware identity requires a new registration.

The control channel requests a separate playback ticket for a downstream session. Playback matches each receipt to its session, turn, sequence, and delivery-attempt token. The device processes queued control and disconnect events after speaker drain before sending a played receipt. Duplex WebRTC conversations are outside this package.

During a configuration refresh, the control lane still runs first. Each spare playback tick can advance one HTTP or JSON step after handling up to two Opus packets. The device acknowledges only a requested revision it received and applied. The wasm3 scenario streams PCM at the scheduled 20 ms cadence while refreshing configuration and interrupting playback.
