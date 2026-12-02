# ChatAudioIO

The Chat and Look drawer toggles become available when the `chat.type` preference is set. The OpenAI worker uses `openAIRealtime`, an 8 kHz mono A-law microphone stream and 24 kHz mono signed PCM output. It accepts `chat.apiKey`, `chat.modelID`, `chat.instructions` and `chat.voiceID`. Defaults for the model, prompt, tool schemas and voice match the original worker. Stopping Chat aborts playback, releases the audio lease and closes the WebSocket. A connection failure requires a new tap on Chat.

## CoreS3 hardware test

The December 1, 2026 trial used an ESP-IDF 5.5.2 host with `CONFIG_STACKCHAN_SERVO_DRIVER="none"`, `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` and `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y`. The LAN fixture sent fragmented OpenAI-format events. A synthetic 420 Hz tone provided a counted test signal. A function call set the happy expression and returned its result. The PC used a temporary in-memory microphone buffer. It recorded counts of frames and distinct A-law codes.

| Trial | Microphone frames at 8 kHz | Distinct A-law codes | Submitted frames at 24 kHz | Output frames at 48 kHz | Mixer peak Q15 | Underruns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Chat toggle, then worker error | 1,600 | 1 | 11,520 | 23,040 | 362 | 0 |
| Manual restart, then clean close | 1,600 | 21 | 0 | 0 | 0 | 0 |

The worker released the speaker on both exits. The fixture observed no unsolicited reconnect during a one-second observation window. The electrical mixer signal establishes playback through the board audio pipeline. No external microphone measured its acoustic output. No hosted provider or real API key participated.

To repeat the test, install Python packages `pyserial`, `esptool` and `websockets==15.0.1`. From `stackchan-idf`, run `python packages/examples/chat_audioio/tests/cores3.py build-fixture --bind PC_LAN_IP -o chat-test.scmod`. Install this package on the diagnostic host, then run `python packages/examples/chat_audioio/tests/cores3.py run --port DEVICE_PORT --bind PC_LAN_IP`. The PC must accept TCP port 8517 on the same LAN. The fixture writes the test preferences `chat.type`, `chat.specifier`, `chat.instructions` and `chat.voiceID`. Save the previous settings before testing when using a configured board.

## Playback boundary on CoreS3

On December 1, 2026, an ESP-IDF 5.5.2 CoreS3 with servo output disabled connected to local OpenAI and Deepgram protocol fixtures. Each peer sent a 440 Hz test signal. The guest reported its first successful submission to the speaker, and the hardware mixer reported its final output count at 48 kHz.

| Protocol | Last input length observed without submission | First submission | Signal + 250 ms silence (source frames) | Output frames | Peak (Q15) | Underruns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| OpenAI, partial Base64 scalar at 24 kHz | 11,997 decoded bytes | 12,000 decoded bytes, before the WebSocket FIN | 7,200 + 6,000 | 26,400 | 295 | 0 |
| Deepgram, consecutive binary messages at 16 kHz | 7,998 bytes | 8,000 bytes | 4,960 + 4,000 | 26,880 | 295 | 0 |

The fixture waited 220 ms below each threshold. For each protocol the board returned to capture, accepted a manual restart after a provider error, and closed its audio lease on a clean peer close. The PC received 1,600 A-law microphone samples on each connection. These checks count samples in the digital pipeline. They did not measure room sound or call a hosted provider. After both tests the operator verified the six original flash regions and the original conversation package at generation 47.

To reproduce a row, pass `--threshold openai` or `--threshold deepgram` to both `build-fixture` and `run` in the commands above. Install the matching fixture package before each run. The extra WebSocket message reporting the speaker sample count belongs to the test package.

## Hume and ElevenLabs configuration

Set `chat.type` to `humeAIEVI` or `elevenLabsAgent`, and set `chat.apiKey` to the corresponding key. An explicit `chat.configID` (Hume) or `chat.agentID` (ElevenLabs) selects the existing remote resource. This path does not access either provider's management API.

To reproduce the Moddable worker's remote provisioning, omit the explicit ID and set the Boolean preference `chat.replaceModdable` to true. **Each new chat session can delete an existing remote agent or configuration named Moddable and create a replacement.** An explicit ID always takes precedence. When both the ID and the opt-in are absent, the guest releases its audio lease and stops. The original worker performed replacement automatically.

The wasm3 fixture uses synthetic data for the list, delete and create responses. It checks that an unrelated resource survives, that a missing match skips deletion, and that cancellation or a denied request closes borrowed HTTP and audio resources. The original model scripts supply the expected creation payloads. The tests use no hosted provider credentials.

## Gemini, Hume and ElevenLabs on CoreS3

The board connected to separate private LAN fixtures with the normal Gemini Live, Hume EVI and ElevenLabs workers. In each trial the fixture received five 320-sample microphone blocks, returned the provider's audio and text messages, checked the result of the happy-expression tool call, and waited for the microphone to resume. The ElevenLabs fixture also verified the pong before the resumed audio.

| Worker | Source rate | 120 ms tone + 250 ms tail, source frames | 800 ms tone + 250 ms tail, source frames | 48 kHz output, short / long | Underruns, short / long |
| --- | ---: | ---: | ---: | ---: | ---: |
| Gemini Live | 24 kHz | 2,880 + 6,000 | 19,200 + 6,000 | 17,760 / 50,400 | 0 / 0 |
| Hume EVI | 48 kHz | 5,760 + 12,000 | 38,400 + 12,000 | 17,760 / 50,400 | 0 / 1 |
| ElevenLabs | 16 kHz | 1,920 + 4,000 | 12,800 + 4,000 | 17,760 / 50,400 | 0 / 0 |

All six runs on December 1, 2026 used the same 440 Hz signal, 48 kHz hardware mixer and disabled servo driver. The mixer peak was 295 Q15 in each run. The long trial held the Base64 scalar below the 250 ms threshold for 220 ms. After adding a quartet that crossed the threshold, the fixture waited for the guest to submit samples before sending the rest of the WebSocket message. Hume included a 44-byte WAV header. The single Hume underrun occurred with a 960-frame write limit. These measurements cover the microphone and digital playback paths. They do not measure acoustic intelligibility or public-provider behavior.

Use the same build and run commands as above with either `--threshold gemini`, `--threshold hume`, or `--threshold eleven` on both commands. Add `--signal-ms 120` to the run command for the shorter signal. The default is 800 ms. Hume and ElevenLabs fixture packages also set `chat.configID` or `chat.agentID` to a local placeholder. Retain and restore the previous NVS when testing a configured board. The fixture accepts connections from the board's reported private address and rejects authentication headers.

### Repeated 48 kHz Hume trial

The same 800 ms split-WAV fixture was repeated on CoreS3 after raising the guest write ceiling to 80 ms per call. With the 24,000-byte speaker ring, three runs returned 0, 0 and 2 mixer underruns. With the 48,000-byte ring, five runs returned 1, 0, 0, 0 and 1. The two nonzero gaps measured 1,255 and 67,745 microseconds. The mixer produced all 50,400 frames each time. Its peak was 295 Q15 in all five larger-ring runs. The average number of queued samples alone does not establish continuous playback.

The original 24,000-byte limit delayed actual playback until 125 ms of audio was queued at 48 kHz. A 48,000-byte ring brings that initial lead to 250 ms, the same as a 24 kHz stream with the smaller ring. The isolated fixture reported the 24,000-byte **input** threshold separately from the hardware mixer's playback and gap counters. No ambient recording was retained.

The final transport comparison used the 48,000-byte playback ring for every run. A diagnostic build recorded cumulative submitted and mixed frames during playback and sent the timeline to the PC after the turn. With the original 512-byte WebSocket buffer, two of six runs exhausted the first 12,000 source frames before the next write. Their mixer gaps were 6,257 and 49,547 microseconds. The delays from submitting the 12,000th frame to the next write ranged from 173 to 360 ms.

The Hume worker now uses a 4,096-byte WebSocket buffer. Ten consecutive fresh boots with the same guest produced 50,400 submitted and 50,400 mixed frames per run, with zero measured underruns and zero longest gap. The corresponding write delays ranged from 76 to 277 ms. The hardware mixer reported peak 295 Q15 on every run. Both groups used the public 800 ms Hume fixture, with the same 220 ms hold below the initial 24,000-byte threshold. Comparing these timings measures the digital playback pipeline on this LAN. The experiment did not use a hosted Hume account or an external acoustic recorder.

To repeat the playback checks, build and install the Hume fixture described above, then repeat its `run --threshold hume --signal-ms 800` command for ten device resets. The fixture reports `mixer_underruns` and `longest_gap_us` at the end of each turn.
