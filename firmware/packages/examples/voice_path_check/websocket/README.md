# WebSocket voice path

Build the normal MOD with `python packages/examples/voice_path_check/build.py settings.json -o voice-path.scmod` from `stackchan-idf`. A minimal settings file follows.

```json
{"route":"websocket","chat":{"type":"openAIRealtime","apiKey":"local-example"}}
```

Choose **Start test** in the Drawer, then speak when **ready: speak** appears. Incoming audio mutes the microphone. After the last speaker buffer drains, **turn completed** appears and the microphone resumes. **Stop test** aborts the session. The connection has a 30-second ready deadline within the overall session deadline. The MOD advertises an empty tool set and responds to unsolicited tool requests with the original worker's `tool_failed` result.

| `chat.type` | Microphone | Speaker |
| --- | --- | --- |
| `openAIRealtime` | 8 kHz A-law | 24 kHz PCM |
| `googleGeminiLive` | 24 kHz PCM | 24 kHz PCM |
| `deepgramAgent` | 8 kHz A-law | 16 kHz PCM |
| `humeAIEVI` | 8 kHz PCM | 48 kHz PCM |
| `elevenLabsAgent` | 16 kHz PCM | 16 kHz PCM |

An existing Hume `configID` or ElevenLabs `agentID` connects directly. With the ID omitted, the original management flow looks up the named `Moddable` configuration or agent, removes a matching entry and creates its replacement. The PC regression exercises these management requests in memory.

The CTest `voice-path-websocket-guests` builds normal MODs, loads them into wasm3 and runs short and multi-packet PCM turns through the host's provider decoders. It also covers connection failure, timeout, cancellation and Hume/ElevenLabs management.

For a CoreS3 LAN trial, build a fixture for one service and install it on a host with the touch console and playback tracing. Replace the bind address with the fixture PC's private IPv4 address. The fixture connects to that PC without sending a provider credential.

```sh
python packages/examples/voice_path_check/websocket/lan_fixture.py build --service gemini --bind 192.168.4.30 -o gemini-local.scmod
python packages/examples/voice_path_check/websocket/lan_fixture.py run --service gemini --bind 192.168.4.30 --port COM12
```

The other fixture service names are `openai`, `deepgram`, `hume` and `eleven`. The peer receives microphone frames and sends two half-second PCM replies. Before reopening the microphone, each provider worker appends 250 ms of silence and drains the speaker. The fixture checks the submitted and mixed sample counts, including this tail, and prints the measured peak and underrun count.

## CoreS3 measurements

On December 1, 2026, COM12 ran each fixture MOD for two turns through a private LAN WebSocket peer. Each reply contained 500 ms of PCM followed by the worker's 250 ms of silence. The 48 kHz mixer produced 72,000 frames over the two replies for every protocol. All five runs had a peak of 71 Q15 and zero measured playback underruns.

| LAN protocol | Source frames, including silence | Display FPS during playback | Longest display interval |
| --- | ---: | ---: | ---: |
| OpenAI | 36,000 | 20.01 | 52.380 ms |
| Gemini | 36,000 | 19.95 | 53.633 ms |
| Deepgram | 24,000 | 19.93 | 57.470 ms |
| Hume | 72,000 | 19.93 | 54.396 ms |
| ElevenLabs | 24,000 | 20.01 | 53.524 ms |

Enable the touch console, `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER`, `CONFIG_STACKCHAN_TRACE_ALL_PLAYBACK_RENDER` and the `none` servo driver to repeat the measurement. Pass `--require-render-trace` to the fixture. FPS divides the number of within-turn display intervals by the combined interval duration.

The peer received 1,600 microphone samples at the start of each turn. The first batch contained a single sample value for each protocol, and the second contained 18–121 distinct values. These trials measured the microphone transport and digital speaker output. Cloud recognition, synthesis quality and room acoustics remain unmeasured.
