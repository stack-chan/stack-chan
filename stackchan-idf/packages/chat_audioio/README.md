# ChatAudioIO

The Chat and Look drawer toggles become available when the `chat.type` preference is set. The OpenAI worker uses `openAIRealtime`, an 8 kHz mono A-law microphone stream and 24 kHz mono signed PCM output. It accepts `chat.apiKey`, `chat.modelID`, `chat.instructions` and `chat.voiceID`. Defaults for the model, prompt, tool schemas and voice match the original worker. Stopping Chat aborts playback, releases the audio lease and closes the WebSocket. A connection failure requires a new tap on Chat.

## CoreS3 hardware test

The December 1, 2026 trial used an ESP-IDF 5.5.2 host with `CONFIG_STACKCHAN_SERVO_DRIVER="none"`, `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` and `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y`. The LAN fixture sent fragmented OpenAI-format events. A synthetic 420 Hz tone provided a counted test signal. A function call set the happy expression and returned its result. The PC used a temporary in-memory microphone buffer. It recorded counts of frames and distinct A-law codes.

| Trial | Microphone frames at 8 kHz | Distinct A-law codes | Submitted frames at 24 kHz | Output frames at 48 kHz | Mixer peak Q15 | Underruns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Chat toggle, then worker error | 1,600 | 1 | 11,520 | 23,040 | 362 | 0 |
| Manual restart, then clean close | 1,600 | 21 | 0 | 0 | 0 | 0 |

The worker released the speaker on both exits. The fixture observed no unsolicited reconnect during a one-second observation window. The electrical mixer signal establishes playback through the board audio pipeline. No external microphone measured its acoustic output. No hosted provider or real API key participated.

To repeat the test, install Python packages `pyserial`, `esptool` and `websockets==15.0.1`. From `stackchan-idf`, run `python packages/chat_audioio/tests/cores3.py build-fixture --bind PC_LAN_IP -o chat-test.scmod`. Install this package on the diagnostic host, then run `python packages/chat_audioio/tests/cores3.py run --port DEVICE_PORT --bind PC_LAN_IP`. The PC must accept TCP port 8517 on the same LAN. The fixture writes the three test preferences `chat.type`, `chat.instructions` and `chat.voiceID`. Save the previous settings before testing when using a configured board.
