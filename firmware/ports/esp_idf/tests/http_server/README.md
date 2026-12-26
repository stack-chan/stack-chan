# Test the HTTP MODs on a CoreS3

Install one MOD at a time on a CoreS3 with Wi-Fi, the Stack-chan voice dictionary and the HTTP-enabled C++ host. Run the following commands from `firmware/ports/esp_idf`. Replace BOARD and PC with their private LAN IPv4 addresses. The speaker will play Japanese text. The tests use expressions, the speaker and Wi-Fi. The tests leave the microphone and servo idle.

* Install the ordinary MCP MOD and configure its `mcp.token` string preference. Supply the same token to the test process using the `STACKCHAN_MCP_TOKEN` environment variable. Run `python tests/http_server/device.py mcp --board BOARD`. This checks health, authentication, initialization, tool discovery, facial expression and speech.
* Install the ordinary AI MOD and run `python tests/http_server/device.py ai --board BOARD`. This checks the root, face, speech and reserved administration routes. This mode sends no chat request.
* To exercise chat, build the credential-free LAN variant with `python tests/http_server/device.py build-fixture --bind PC -o ai-local.scmod`. Install that package and run `python tests/http_server/device.py concurrent --board BOARD --bind PC`. The board needs access to TCP port 8517 on the PC. The test checks the board's fixture endpoint before sending chat. The PC holds a Responses-compatible reply while sending a duplicate chat to the board. Both the normal and HTTP 503 trials must return one busy reply and call the provider once. A third independent chat must succeed.

The Japanese test sentence is 「今日は晴れです。テストします。」. The native wasm3 test runs the actual dictionary, synthesizer and guest, then checks for nonzero PCM and release of the speaker lease. The device HTTP test checks the reply after on-device playback. Neither test measures sound acoustically. The PC provider returns a fixed sentence. This validates response decoding and playback independently of an external account, model and TLS service.

## CoreS3 measurements

On December 1, 2026, the ESP-IDF 5.5.2 host and separately installed wasm3 MODs ran on one CoreS3 over Wi-Fi. The normal MCP and AI packages both completed the mixed Japanese speech test above. MCP checked the Bearer challenge and authenticated tool calls. AI checked the 200 and 501 routes. The following mixer readings came from the LAN fixture variant running the same chat, dictionary and speaker code. The user-facing response to each overlapping request was HTTP 200 with お話中です.

| Provider result | Spoken phrase | Submitted frames at 24 kHz | Mixer frames at 48 kHz | Peak Q15 | Underruns | Longest gap | Busy reply | Provider calls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 200 | 今日は晴れです。テストします。 | 54,099 | 108,198 | 252 | 0 | 0 µs | 60 ms | 1 |
| 503 | わかりません！ | 21,699 | 43,398 | 232 | 0 | 0 µs | 201 ms | 1 |

The next independent chat succeeded after the 503. The fixture requested playback statistics after each primary request finished. The tests used an on-device dictionary and synthesizer for every utterance. The PC supplied a fixed Responses-compatible message or an HTTP 503. No external API or microphone took part. The timing is for one LAN run per provider outcome.

A second CoreS3 trial exercised the streamed Responses implementation and its 45-second deadline against the credential-free LAN fixture. All four requests carried `stream: true`, `store: false`, and client-held input history. Each failed turn contributed its user input to the next request. Only the successful response contributed an assistant message. The fixture returned the following results.

| Provider outcome | Duplicate reply | Submitted at 24 kHz | Output at 48 kHz | Underruns |
| --- | ---: | ---: | ---: | ---: |
| HTTP 200 with response.completed | 72 ms | 54,099 | 108,198 | 0 |
| HTTP 503 | 205 ms | 21,699 | 43,398 | 0 |
| HTTP 200 with response.failed | 65 ms | 21,699 | 43,398 | 0 |

Each concurrent request received お話中です and triggered no additional provider call. A fourth independent chat succeeded. The firmware used ESP-IDF 5.5.2 and the no-motion driver. All six flash regions matched their pre-test contents after restoration and the original conversation MOD booted from slot B, generation 47.
