# Offline Japanese Synthesis with `stackchan-voice` (C++)

`stackchan-voice` is the offline Japanese text-to-speech engine compiled into the CoreS3 C++ host. It converts Japanese UTF-8 text (including kanji) using a flash-resident reading dictionary, synthesizes 8 kHz mono PCM via the vendored Klatt-lite formant engine (`aq_synth.c`), and linearly upsamples to 24 kHz mono for CoreS3 speaker playback.

During playback through `ctx.audio.speaker`, the CoreS3 audio runtime acquires the speaker without opening the microphone and drives the face mouth animation automatically from `playbackStats().outputLevelQ15` ([`stackchan_mod.cpp`](../../main/stackchan_mod.cpp)). Unlike the Moddable port, the CoreS3 C++ port has no browser WASM simulator target.

## Flash Partition and Vendored Source

The CoreS3 C++ host stores the reading dictionary in a dedicated 2 MiB flash partition (`voice_dict`, data subtype `0x42`) defined in [`partitions.csv`](../../partitions.csv):

- **Dictionary asset**: `firmware/vendor/stackchan-voice/data/stackchan-ja.aqd` (Contemporary Written Japanese UniDic 3.1.1, modified BSD license; checksums recorded in [`VENDOR_SOURCE.json`](../../../../vendor/stackchan-voice/VENDOR_SOURCE.json), [`LICENSE`](../../../../vendor/stackchan-voice/LICENSE), and [`NOTICE`](../../../../vendor/stackchan-voice/NOTICE)).
- **Host lookup**: [`main/stackchan_dictionary.cpp`](../../main/stackchan_dictionary.cpp) maps `voice_dict` via `esp_partition_find_first` and runs `CAqK2R_Convert` (`stackchan_text_to_koe`) with a PSRAM work buffer.
- **Provisioning**:
  - From a release bundle (`cores3-host.zip`), `python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT` writes the bootloader, partition table, host binary, initial MOD, and `stackchan-ja.aqd` into `voice_dict` ([`firmware.py`](../../tools/firmware.py)).
  - From an ESP-IDF source build, [`CMakeLists.txt`](../../CMakeLists.txt) registers `esptool_py_flash_to_partition(flash voice_dict ...)` so `idf.py flash` writes the dictionary automatically.

## MOD APIs: Standalone Speech and Conversation TTS

The host exposes `KoeSynth` ([`runtime/stackchan_koe.hpp`](../../../../runtime/stackchan_koe.hpp)) over the `SC_KOE_*` ABI ([`koe_abi.h`](../../../../abi/include/stackchan/koe_abi.h)). MODs access it through two C++ SDK headers:

### 1. Standalone Speech (`koe.hpp`)

For one-shot Japanese speech, call `speakJapanese()` from [`sdk/providers/include/stackchan/koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp):

```cpp
#include "stackchan/koe.hpp"

stackchan::Status setup(stackchan::StackchanContext& ctx) {
    return stackchan::voice::speakJapanese(ctx.audio.speaker, "こんにちは、スタックチャンです。");
}
```

For custom speed, voice preset, or explicit playback control, use `StackchanVoice` directly:

- `say(text, speed = 100, cute = false)` converts UTF-8 Japanese text through `voice_dict` and starts synthesis.
- `setKoe(koe, speed = 100, cute = false)` accepts raw ASCII `koe` notation (bytes `32`–`126`) directly without dictionary lookup.
- `read24(samples, capacity)` reads 24 kHz mono PCM (up to `3 * SC_KOE_FRAME = 768` samples per call); `read(MonoPcm<256>&)` reads native 8 kHz PCM (`SC_KOE_RATE = 8000`).
- `close()` ends the active host synthesis session.

Limits and settings:

- Maximum input length is `SC_KOE_MAX_TEXT = 2047` bytes. Only one `KoeSynth` session can be active at a time (`SC_BUSY` otherwise).
- `speed` must be non-zero (`100` is normal); `cute = false` selects voice `0` (`normal`), `cute = true` selects voice `1` (`cute`).
- Speaker loudness follows NVS `tts.volume` (default `10`% on CoreS3) combined with `speaker.runtime.setVolume(0.0f..1.0f)`. The host does **not** automatically apply `tts.voice` or `tts.speed` preferences to `KoeSynth`; read them with [`Preference::get()`](../../../../sdk/core/include/stackchan/preferences.hpp) if your MOD wants user-configurable defaults.

### 2. Conversation TTS Provider (`stackchan_voice_tts.hpp`)

To plug `stackchan-voice` into `CascadedConversation`, use `StackchanVoiceTTS` ([`stackchan_voice_tts.hpp`](../../../../sdk/providers/include/stackchan/stackchan_voice_tts.hpp)):

```cpp
#include "stackchan/stackchan_voice_tts.hpp"

stackchan::voice::StackchanVoiceTTS tts(/*speed=*/100, /*cute=*/false);
// Pass to CascadedConversation; open() accepts voice "default", "normal", or "cute" at {24000, 1}.
```

`StackchanVoiceTTS` reports `{Input::segmented, Output::streaming}`, requires mono 24 kHz (`{24000, 1}`), and exposes both `open(Options)` (Japanese text via `voice_dict`) and `openKoe(Options)` (raw `koe` notation). See [STT/TTS Adapter Guide (Japanese)](./stackchan-voice-adapters.md) for the exact `write()` / `flush()` / `endInput()` / `read()` contract.

## Singing with `koe` Notation

The vendored `aq_synth.c` synthesizer supports equal-tempered singing notes in `koe` notation (`#<A-G>[+/-]<octave>[,<ms>]` for notes and `#R,<ms>` for rests). One note pins the next mora to an exact output duration (unaffected by `speed`), with a short portamento and delayed vibrato on sustained notes.

Unlike the Moddable JS host, the C++ MOD API has **no `context.audio.sing()` method** and no block-editor score helper. Instead, pass raw `koe` notation to `StackchanVoice::setKoe()` (or `StackchanVoiceTTS::openKoe()`) and stream the 24 kHz PCM to `ctx.audio.speaker`:

```cpp
#include "stackchan/koe.hpp"

stackchan::Status singTwinkle(stackchan::StackchanContext& ctx) {
    using namespace stackchan;
    using namespace stackchan::voice;

    constexpr Text score =
        "#C4,450ki#C4,450ra#G4,450ki#G4,450ra"
        "#A4,450hi#A4,450ka#G4,900ru#R,150";

    StackchanVoice voice;
    auto status = ctx.audio.speaker.runtime.acquire({100, 2048});
    if (status.isErr())
        return status;

    status = voice.setKoe(score, 100, /*cute=*/false);
    if (status.isOk()) {
        MonoPcm<3 * SC_KOE_FRAME> block{24000, {}};
        while (status.isOk()) {
            auto count = voice.read24(block.samples, 3 * SC_KOE_FRAME);
            if (count.isErr()) { status = Status::err(count.error()); break; }
            if (!count.value()) break;
            status = ctx.audio.speaker.write(block, count.value());
        }
        voice.close();
    }
    auto drained = status.isOk() ? ctx.audio.speaker.runtime.drainPlayback() : Status::ok({});
    auto released = ctx.audio.speaker.runtime.release();
    if (status.isErr()) return status;
    return drained.isErr() ? drained : released;
}
```

## Offline sanoTTS-jp Status on CoreS3 C++

`sanoTTS-jp` is **not supported** in the CoreS3 C++ host or C++ MOD SDK (`partitions.csv` has no model partition and no C++ inference provider is linked). In the C++ `ai_conversation` sample, setting NVS `tts.type = "sanotts"` falls back to `StackchanVoiceTTS` for push-to-talk replies. See [CoreS3 C++ sanoTTS-jp status (Japanese)](./sanotts_ja.md) for details and alternatives, or the [Moddable JS sanoTTS-jp guide](../../../moddable/docs/voice/sanotts_ja.md) if you need sanoTTS-jp on CoreS3.

## Verification

1. **Confirm the dictionary partition**: Ensure the device was provisioned with `firmware.py setup cores3-host.zip --port PORT` (or `idf.py flash` from `firmware/ports/esp_idf/`).
2. **Build and run a test MOD**: Build a minimal MOD calling `speakJapanese()` or `singTwinkle()`, or build the bundled [`packages/examples/mcp/mod.cpp`](../../../../packages/examples/mcp/mod.cpp) (whose `say_message` tool invokes `speakJapanese()`):
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/mcp/mod.cpp --std c++20 -o mcp.scmod
   python3 ports/esp_idf/tools/mod.py install mcp.scmod --port PORT
   ```
3. **Check behavior**:
   - Kanji input plays without network access and moves the mouth in sync with audio level.
   - An unreadable word or missing dictionary returns `SC_INVALID` / `SC_IO` without leaving the speaker locked (provided `voice.close()` and `runtime.release()` are called).
   - Passing a `#C4,450ki...` string to `setKoe()` plays pitched notes at the specified durations.
