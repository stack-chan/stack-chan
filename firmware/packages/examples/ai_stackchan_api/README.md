# AI Stack-chan HTTP API MOD

Build from `stackchan-idf` with `python3 tools/mod.py build packages/examples/ai_stackchan_api/mod.cpp -o ai_stackchan_api.scmod`. The ordinary MOD serves port 8080. POST URL-encoded forms to `/face` (expression), `/speech` (say) and `/chat` (text). Read `/` or `/face` with GET. The original settings, key and role administration routes return 501. Physical buttons A and B trigger the speech and greeting tests when available.

Chat uses the configured string preference `ai.token` for the Responses API and selects `ai.model` when configured (default `gpt-4o-mini`). It requests streamed events with `store: false`. User input and appended model items stay in MOD memory for at most eight turns and 16,384 serialized UTF-16 code units. A failed or incomplete turn retains the items reported by the original agent. The device converts Japanese text with its installed voice dictionary and plays mono PCM at 24 kHz. The automated tests use a local provider fixture. A second chat request during an active chat receives HTTP 200 with お話中です. It does not start another provider or speech call.

See the [LAN device test](../../../ports/esp_idf/tests/http_server/README.md) for commands and coverage.
