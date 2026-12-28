# Voice Conversation Quickstart (CoreS3 C++)

The CoreS3 C++ host runs voice applications as WebAssembly MODs built with the [CoreS3 C++ MOD SDK](../../../../sdk/README.md). Unlike the Moddable JavaScript port, MODs run without a heap allocator, exceptions, or Promises: conversation state advances synchronously from the MOD timer loop over caller-owned buffers.

This guide walks through running the bundled [AI conversation example](../../../../packages/examples/ai_conversation/mod.cpp), choosing a conversation backend, wiring a custom cascaded pipeline, and adding tools or camera vision.

## Run the `ai_conversation` Sample

Build and install the C++20 sample from the `firmware/` directory (or the root of an extracted `mod-sdk.zip`). Replace `PORT` with your CoreS3 serial port.

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
python3 ports/esp_idf/tools/mod.py install ai.scmod --port PORT
```

Before installing a custom MOD, configure Wi-Fi and preferences using the initial default MOD (see the [CoreS3 C++ host README](../../README.md) and [SDK setup steps](../../../../sdk/README.md)). The sample reads these NVS preferences:

| Domain | Key | Default | Purpose |
| --- | --- | --- | --- |
| `ai` | `token` | *(required)* | OpenAI API key for Whisper, Responses, Speech, and Live WebRTC |
| `ai` | `model` | `gpt-4o-mini` | Responses API model used in push-to-talk mode |
| `ai` | `voice` | `alloy` | OpenAI Speech voice used in push-to-talk mode |
| `tts` | `type` | *(unset)* | When set to `sanotts`, push-to-talk falls back to offline `StackchanVoiceTTS` instead of OpenAI Speech (see [sanoTTS-jp status](./sanotts_ja.md)) |
| `tts` | `volume` | `10` | Host speaker volume percentage (0–100) |

After boot, open the Drawer and select **AI 会話** once per launch (switching modes requires a restart):

- **押して話す (Push-to-Talk)**: Hold the on-screen **押して話す** face button (the CoreS3 host in [`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) provides only the physical `power` button, not physical Button A) and speak for up to 6 seconds (96,000 samples at 16 kHz mono). Release to run Whisper STT, OpenAI Responses with `set_emotion` / `observe` tools, and TTS playback. Use Drawer **会話を終了** to close the session and clear history.
- **Live WebRTC**: Opens a native ESP WebRTC session via **OpenAI 会話** (`gpt-live-1.2` with hosted `gpt-6-luna` delegation and `harema` voice) and maps live transcript decisions to expressions, hands, and props. Toggle **マイクミュート** while connected. When the host is built with `STACKCHAN_ENABLE_WAKENET=ON` and network + API key are ready, **ウェイクワード待機** enables local “Hi, Stack Chan” wake-word detection ([`wake_listening.hpp`](../../../../packages/examples/ai_conversation/live/wake_listening.hpp)).

> External API calls incur provider usage charges. Do not embed API keys in MOD source code; load them from NVS preferences at runtime.

## Choose a Conversation Backend

Select the C++ SDK entry point that matches your transport and turn-control model:

| Backend | SDK Header & Type | Audio Owner | Turn Owner | Text Submit / Completion | Notes |
| --- | --- | --- | --- | --- | --- |
| Cascaded (STT → Agent → TTS) | [`cascaded_conversation.hpp`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp) (`CascadedConversation`) | MOD via `ConversationPipeline` | Client (MOD) | `Role::user` text only; `playback` completion | Fixed-memory step machine; reusable only until interruption/close |
| OpenAI Live WebRTC | [`webrtc_conversation.hpp`](../../../../sdk/core/include/stackchan/webrtc_conversation.hpp) (`LiveConversation`, `LiveSession`) | Host (`live_peer`, `ownsAudio = true`) | Provider | Unsupported (`SC_UNAVAILABLE`) | Full-duplex Opus over WebRTC; supports decision subscriptions and WakeNet handoff |
| USB Dock Remote | [`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp) (`ctx.conversation.remoteSession`) | Host USB Dock | Remote host | Unsupported via `ConversationPipeline` | See [`packages/examples/dock_bridge/mod.cpp`](../../../../packages/examples/dock_bridge/mod.cpp) |
| Text-only Responses | [`responses_text.hpp`](../../../../sdk/providers/include/stackchan/responses_text.hpp) (`ResponsesTextSession`) | None | Client (MOD) | Synchronous text turn | Supports OpenAI HTTPS and LAN `http://` endpoints without audio |

**Unsupported JS topologies**: The C++ MOD SDK does not currently include high-level `ChatConversation` (ChatAudioIO) or `XiaoZhi` providers for `ConversationPipeline`. Lower-level wire helpers exist in the host ABI ([`chat_audioio_abi.h`](../../../../abi/include/stackchan/chat_audioio_abi.h), `SC_WS_XIAOZHI_V1`), but turnkey conversation adapters are not shipped in `firmware/sdk/`.

## Build a Cascaded Pipeline in C++

`ConversationPipeline<Provider>` ([`voice.hpp`](../../../../sdk/core/include/stackchan/voice.hpp)) acquires the shared CoreS3 microphone/speaker lease (default `sc_budget{250, 24000}`: 250 ms, 24,000 bytes), checks capabilities on `submit()`, and coordinates mute, volume, interruption, and teardown. Because Wasm MODs have no dynamic allocator or global destructors, wrap the single-use pipeline in `PipelineSlot<Provider>` ([`pipeline_slot.hpp`](../../../../sdk/core/include/stackchan/pipeline_slot.hpp)).

```cpp
#include "stackchan/cascaded_conversation.hpp"
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/pipeline_slot.hpp"
#include "stackchan/responses_model.hpp"
#include "stackchan/tool_agent.hpp"
#include "stackchan/whisper_stt.hpp"

using namespace stackchan;
using namespace stackchan::voice;

struct EmptyTools final : ToolSet {
    View<FunctionDefinition> definitions() const override { return {}; }
    ProviderResult<FunctionOutput> execute(const FunctionCall&, const ToolContext&) override {
        return ProviderResult<FunctionOutput>::err({Failure::Code::toolFailed, "No tools"});
    }
};
```

Construct the providers in static or MOD-owned storage (see [`ai_conversation/ptt/speech.hpp`](../../../../packages/examples/ai_conversation/ptt/speech.hpp) for reusing a single `union MediaWorkspace` across STT, LLM, and TTS to fit inside the 512 KiB Wasm memory limit):

1. Start the pipeline with `PipelineSlot::start(...)`, passing `ctx.audio.microphone`, `ctx.audio.speaker`, `conversation`, budget `{250, 24000}`, initial `microphoneMuted = true`, optional history (up to 8 `InputItem`s), and an event callback.
2. Call `pipeline->check()` periodically from `Mod::onTimer` so fatal errors or cancelled scopes trigger cleanup even when idle.
3. For a **text submission**, call `pipeline->submit(InputMessage{Role::user, {&part, 1}})`. Verify `accepted.value().completion == ConversationSubmission::Completion::playback`, then drive the turn phases:
   - `conversation.prepareAgent()` → `conversation.collectAgent(turnId)` (with a direct `ToolAgent`, `collectAgent()` invokes `agent.run()` itself, so do not call `agent.run()` or `agent.begin()` / `agent.advance()` beforehand; for cooperative per-tick stepping, wrap `ToolAgent` in an `Agent` adapter whose `run()` returns the finished `result()`, as [`DialogueAgent`](../../../../packages/examples/ai_conversation/ptt/history.hpp) does)
   - `conversation.openReply(voice, {24000, 1})` → `conversation.writeReply()` → `conversation.sealReply()`
   - Loop `conversation.readReply(pcm.samples, capacity)` and `ctx.audio.speaker.write(pcm, count)` until `readReply()` returns `0`
   - Call `conversation.drainTurn(turnId)` to flush the speaker and mark `accepted.value().done()` as `TurnStatus::completed`
4. For **microphone push-to-talk**, unmute with `pipeline->setMicrophoneMuted(false)`, call `conversation.beginSpeech("ptt", {16000, 1})`, feed `ctx.audio.microphone.read(mic)` into `conversation.appendSpeech(...)`, then mute and call `conversation.finishInput()` followed by `conversation.endSpeech()`. Pass the recognized `Text` into `pipeline->submit(...)`. See [`ai_conversation/ptt/mode.hpp`](../../../../packages/examples/ai_conversation/ptt/mode.hpp) for the complete timer state machine.

### Audio Lease, Interruption, and Closing Rules

- **Volume and mute**: `pipeline->setVolume(gain)` accepts `0.0f`–`1.0f` and scales against the host NVS `tts.volume` setting; it can be called before `start()` (or via `PipelineSlot::start(options, volume)`). `setMicrophoneMuted()` can also be set before `start()`. On `LiveConversation`, `setVolume()` returns `SC_UNAVAILABLE` (configure `sc_live_options::volume_percent` instead) and `open()` rejects `microphoneMuted = true` or non-empty initial history with `SC_UNAVAILABLE`.
- **Capability checks**: `CascadedConversation::capabilities()` currently declares `textInput = true`, `imageInput = false`, `submitCompletion = playback`, and `inputRoles = 1` (`Role::user` only). Submitting `Role::system`, `Role::developer`, or non-text `InputContent` returns `SC_UNAVAILABLE`.
- **Interruption**: Calling `pipeline->interrupt()` aborts active playback and closes open STT/TTS streams. Both `CascadedConversation` and `LiveConversation` report `Interruption::History::restartRequired`, causing `ConversationPipeline::interrupt()` to close the pipeline. Start a new session through `PipelineSlot` after cleanup succeeds.
- **Draining on close**: `close()` defaults to `CloseOptions::Mode::abort`. To play a response to completion before closing, consume `readReply()` until it returns `0`, then call `close({CloseOptions::Mode::drain})`. Calling drain-close while PCM is still unread returns `SC_BUSY`. Passing a non-zero `timeoutMs` returns `SC_INVALID` because synchronous audio drivers cannot enforce a drain deadline.
- **Quarantine on cleanup failure**: If `close()` returns an error, `PipelineSlot` quarantines its storage and returns `SC_IO` on subsequent calls so late callbacks cannot touch recycled memory. Do not ignore cleanup failures.

## Add Tools or Camera Vision

To give the LLM callable actions, implement `ToolSet` and pass it to `ToolAgent<>` ([`tool_agent.hpp`](../../../../sdk/core/include/stackchan/tool_agent.hpp)). Tool handlers run only when `ToolAgent` processes a completed `FunctionCall` from the model—never from partial transcripts. See [AI tool execution and MCP](./ai-tools.md) for manual argument validation, fixed buffer budgets, and MCP server integration.

To answer visual questions from the CoreS3 camera, combine `Vision<MaxImage, MaxText>` ([`vision.hpp`](../../../../sdk/core/include/stackchan/vision.hpp)) with `ResponsesModel` (`capabilities().image == true`):

```cpp
#include "stackchan/vision.hpp"

// Inside a tool or MOD handler where ctx.camera.available() is true:
stackchan::voice::Vision<32768, 4096> vision;
auto observed = vision.observe(
    ctx.camera, model, "What is in front of me?", scope,
    [&] {
        auto t = ctx.lifecycle.epochMilliseconds();
        return t.isOk() ? t.value() : uint64_t{0};
    });
ctx.camera.stop();
```

`Vision::observe()` captures a `176x144` JPEG frame, verifies `model.capabilities().image`, sends the image with the question to `LLM::createResponse()`, and releases the camera frame before returning `Observation{text, capturedAtMs}`. Always stop the camera sensor (`ctx.camera.stop()`) when observation finishes (see [`ai_conversation/ptt/tools.hpp`](../../../../packages/examples/ai_conversation/ptt/tools.hpp)).

## Verification

1. **Compile check**: Build `ai_conversation` (or your MOD) with `mod.py build ... --std c++20` and confirm a `.scmod` artifact is emitted without linker overflow (Wasm linear memory cap is 512 KiB).
2. **SDK packaging & boundary checks** (requires a full repository checkout): `standalone.py` expects a directory containing **both** `mod-sdk.zip` and `cores3-host.zip`—either the extracted `stack-chan-cores3-cpp` GitHub Actions artifact, or `firmware/ports/esp_idf/build/dist` built locally in an ESP-IDF 6.1 shell with `clang` and `lld`. Even when using the distributed artifact, `standalone.py` rebuilds and compares MODs from the checkout source and `mod-sdk.zip`, so a **full repository checkout at the same revision that produced the artifact**, a wasm32-capable `clang++`, and a matching-version `wasm-ld` are required. Always run the local-build block below from the root of a full repository checkout inside a `set -e` subshell so a build failure stops immediately without packaging a stale `build/default.scmod` or proceeding to the checks (and without exiting your shell):
   ```sh
   (
     set -e
     cd firmware/ports/esp_idf
     python prepare.py
     idf.py build
     python tools/mod.py export-sdk -o build/dist/mod-sdk.zip
     python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/default.scmod
     python tools/firmware.py package --default-mod build/default.scmod -o build/dist/cores3-host.zip
     python ../../sdk/tests/standalone.py build/dist
     python tests/host_components.py build
   )
   ```
   (If you downloaded the `stack-chan-cores3-cpp` artifact instead of building locally, check out the same revision that produced the artifact and run `python3 sdk/tests/standalone.py /path/to/stack-chan-cores3-cpp` from `firmware/`, replacing `/path/to/stack-chan-cores3-cpp` with your extracted artifact directory; `host_components.py` requires a local `idf.py build`.)
3. **On-device smoke check**:
   - Confirm Wi-Fi is connected and `ai.token` is set in NVS.
   - In **押して話す**, hold the on-screen **押して話す** face button for 2–3 seconds, speak a short sentence, and verify transcript capture, reply playback, and mouth movement; hold past 6 seconds to confirm the `6秒以内で話してね` guard triggers cleanly.
   - In **Live WebRTC**, toggle **OpenAI 会話** and verify the balloon progresses through `OpenAI に接続中` → `OpenAI 会話中`, and toggling off returns to idle.

## Related Documents

- [AI Tool Execution and MCP](./ai-tools.md)
- [STT/TTS Adapter Guide (Japanese)](./stackchan-voice-adapters.md)
- [Text-to-Speech Guide](./text-to-speech.md)
- [Offline stackchan-voice TTS](./stackchan-voice.md)
- [Conversation Boundaries](../../../../../docs/architecture/voice-conversation-boundaries.md)
