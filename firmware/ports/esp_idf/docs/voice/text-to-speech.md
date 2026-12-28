# Text-to-Speech on CoreS3 (C++)

[日本語](./text-to-speech_ja.md)

The CoreS3 C++ host and [C++ MOD SDK](../../../../sdk/README.md) separate host built-in kana speech, host-backed offline Japanese dictionary synthesis, and remote HTTP/HTTPS TTS providers. Choose the path that matches your text input (kana vs. kanji), network availability, and voice requirements.

## Speech Paths at a Glance

| Path | Header / API | Input | Audio Output | Network | Notes |
| --- | --- | --- | --- | --- | --- |
| Built-in kana speech | [`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp) (`ctx.audio.say`, `AudioLease::startSay`) | UTF-8 kana (max 4,096 B) | 24 kHz mono (`FormantTTS` / `jtts`) | None | Always built into host; no kanji reading dictionary |
| Offline Japanese + kanji | [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp) (`speakJapanese`, `StackchanVoice`), [`stackchan_voice_tts.hpp`](../../../../sdk/providers/include/stackchan/stackchan_voice_tts.hpp) (`StackchanVoiceTTS`) | UTF-8 Japanese or raw `koe` (max 2,047 B) | 8 kHz or 24 kHz mono | None | Uses `voice_dict` flash partition; also supports singing. See [stackchan-voice](./stackchan-voice.md) |
| VOICEVOX | [`voicevox.hpp`](../../../../sdk/providers/include/stackchan/voicevox.hpp) (`voicevox::VoicevoxTTS`) | UTF-8 text (max 1,024 B) | 24 kHz mono WAV stream | LAN / HTTP | Calls `/audio_query` and `/synthesis` |
| OpenAI Speech | [`openai_speech_tts.hpp`](../../../../sdk/providers/include/stackchan/openai_speech_tts.hpp) (`OpenAISpeechTTS`) | UTF-8 text (max 4,096 UTF-16 units) | 24 kHz mono raw PCM | Internet / HTTPS | Default model `tts-1`, voice `alloy` |
| Windows TTS bridge | [`windows_tts.hpp`](../../../../sdk/providers/include/stackchan/windows_tts.hpp) (`WindowsTts`) | UTF-8 text (max 3,000 B) | 16 kHz mono raw PCM | LAN / HTTP(S) | `POST text/plain; charset=utf-8` |

> Unlike the Moddable JS host, setting `tts.type` in NVS preferences does **not** switch the backend behind `ctx.audio.say()`. On the C++ host, `ctx.audio.say()` always invokes the local `FormantTTS` renderer ([`formant_tts.cpp`](../../components/speech/formant_tts.cpp)), and NVS `tts.volume` (default `10`%) controls overall speaker volume ([`cores3_audio.cpp`](../../components/voice/cores3_audio.cpp)).

## Offline Speech in a MOD

### 1. Built-in Kana Speech (`ctx.audio.say` and `AudioLease`)

Use `ctx.audio.say()` for short blocking kana utterances, or acquire `AudioChannel::speech` for non-blocking playback with completion callbacks (`Mod::onSpeechEnded`):

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speech;

Status setup(StackchanContext& ctx) {
    // Blocking kana synthesis (FormantTTS / jtts)
    auto sync = ctx.audio.say("こんにちは");
    if (sync.isErr())
        return sync;

    // Non-blocking kana synthesis; completion arrives in onSpeechEnded
    auto lease = ctx.audio.acquire(AudioChannel::speech);
    if (lease.isErr())
        return Status::err(lease.error());
    speech = lease.value();
    auto op = speech.startSay("すたっくちゃんです");
    return op.isOk() ? Status::ok({}) : Status::err(op.error());
}

Status onSpeechEnded(StackchanContext& ctx, SpeechEnded ended) {
    if (ended.reason != SpeechEndReason::completed)
        ctx.showBalloon("speech failed");
    return speech.close();
}

Status close(StackchanContext&) {
    return speech.close();
}

constexpr Mod mod{.onContextCreated = setup, .onClose = close, .onSpeechEnded = onSpeechEnded};
} // namespace
STACKCHAN_MOD(mod)
```

While `AudioChannel::speech` plays, an active `AudioChannel::media` stream is automatically paused and resumed afterward ([`audio_channels.cpp`](../../../../runtime/audio_channels.cpp)).

### 2. Offline Japanese with Kanji (`speakJapanese`)

If your text contains kanji, call `stackchan::voice::speakJapanese()` from [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp), which uses the `voice_dict` partition:

```cpp
#include "stackchan/koe.hpp"

Status setup(StackchanContext& ctx) {
    return stackchan::voice::speakJapanese(ctx.audio.speaker, "こんにちは、スタックチャンです。");
}
```

See [Offline stackchan-voice TTS](./stackchan-voice.md) for speed/voice options, `StackchanVoiceTTS`, and singing.

## Remote TTS Providers

Remote providers implement the `stackchan::voice::TTS` contract (`open()` → `write()` → `endInput()` → `output().read()` → `close()`). Your MOD acquires `ctx.audio.speaker.runtime`, writes PCM chunks to `ctx.audio.speaker`, drains playback, and releases the runtime.

### VOICEVOX Engine (`VoicevoxTTS`)

Start `voicevox_engine` on your local network (for example at `http://192.168.1.10:50021`), ensure CoreS3 is connected to Wi-Fi, and stream 24 kHz mono WAV output:

```cpp
#include "stackchan/mod.hpp"
#include "stackchan/voicevox.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;

voicevox::VoicevoxTTS tts("http://192.168.1.10:50021", 1); // speaker ID = 1
MonoPcm<960> pcm{24000, {}};

Status speakWithVoicevox(StackchanContext& ctx, Text text) {
    auto opened = tts.open({"default", {24000, 1}, {}});
    if (opened.isErr())
        return Status::err(SC_IO);
    auto* synth = opened.value();

    auto result = Status::ok({});
    if (synth->write(text).isErr() || synth->endInput().isErr())
        result = Status::err(SC_IO);

    auto& audio = ctx.audio.speaker.runtime;
    if (result.isOk())
        result = audio.acquire({250, 24000});
    if (result.isOk()) {
        while (true) {
            auto n = synth->output().read(pcm.samples, 960);
            if (n.isErr()) { result = Status::err(SC_IO); break; }
            if (!n.value()) break;
            result = ctx.audio.speaker.write(pcm, n.value());
            if (result.isErr()) break;
        }
        auto drained = result.isOk() ? audio.drainPlayback() : Status::ok({});
        auto released = audio.release();
        if (result.isOk())
            result = drained.isErr() ? drained : released;
    }
    synth->close();
    return result;
}
} // namespace
```

Pass a decimal string such as `"3"` in `Options::voice` to override the default speaker ID. `VoicevoxTTS` requires the server to return 24 kHz 16-bit mono PCM WAV and limits input text to 1,024 bytes and `/audio_query` JSON to 16 KiB.

### OpenAI Speech (`OpenAISpeechTTS`) and Windows TTS (`WindowsTts`)

The same playback loop works with the other bundled remote providers:

- **`OpenAISpeechTTS`** ([`openai_speech_tts.hpp`](../../../../sdk/providers/include/stackchan/openai_speech_tts.hpp)): Construct with `OpenAISpeechTTS(apiKey, "tts-1", "https://api.openai.com/v1/audio/speech")` (load `apiKey` from NVS `ai.token`). Open with `{24000, 1}` and a voice name such as `"alloy"`. Supports up to 4,096 UTF-16 code units per request.
- **`WindowsTts`** ([`windows_tts.hpp`](../../../../sdk/providers/include/stackchan/windows_tts.hpp)): Construct with `WindowsTts("http://<host>/tts")`. Open with `{16000, 1}` and `"default"` or `"Microsoft Haruka Desktop"`. Sends `text/plain; charset=utf-8` (max 3,000 UTF-8 bytes) and reads raw 16 kHz mono s16le PCM.

## Unsupported Features and Alternatives

Several TTS workflows from the Moddable JS port are not built into the C++ CoreS3 port:

| Moddable JS Feature | C++ CoreS3 Status | Alternative |
| --- | --- | --- |
| Pregenerated WAV pipeline (`speeches.js`, `npm run generate-speech-*`) | Not provided | For short fixed phrases, use `ctx.audio.say()` / `speakJapanese()`, embed small `int16_t` PCM arrays within the 512 KiB Wasm memory limit, or serve audio over HTTP |
| Google Cloud TTS / Coqui AI TTS | No bundled provider class | Implement a custom `stackchan::voice::TTS` adapter over `Http` and `HttpPcmBody` (see [Adapter Guide (Japanese)](./stackchan-voice-adapters.md)) |
| ElevenLabs TTS | No bundled `TTS` provider class | The host HTTP ABI supports the `xi-api-key` header via `Http::Credential::elevenLabsKey` ([`http_auth_abi.h`](../../../../abi/include/stackchan/http_auth_abi.h)), so a custom MOD `TTS` adapter can call ElevenLabs directly |
| Offline sanoTTS-jp | Not supported | Use `StackchanVoice` / `StackchanVoiceTTS` or remote TTS; see [sanoTTS-jp status](./sanotts_ja.md) |

## Build and Verification

Build and install your TTS MOD from `firmware/`:

```sh
python3 ports/esp_idf/tools/mod.py build path/to/mod.cpp --std c++20 -o tts_test.scmod
python3 ports/esp_idf/tools/mod.py install tts_test.scmod --port PORT
```

Verify each path on CoreS3:

1. **Volume**: Check speaker output with the initial MOD's volume settings (`tts.volume` defaults to `10`%).
2. **Offline kana**: Confirm `ctx.audio.say("こんにちは")` speaks without Wi-Fi and animates the mouth.
3. **Offline kanji**: Confirm `speakJapanese()` succeeds (if `SC_IO` is returned, verify the `voice_dict` partition was flashed with `firmware.py setup`).
4. **Remote TTS**: Confirm `ctx.connectivity.network()` returns `NetworkState::connected` before calling `VoicevoxTTS`, `OpenAISpeechTTS`, or `WindowsTts`, and verify playback finishes cleanly before `audio.release()`.
