# 音声合成（TTS）の使い方（CoreS3 C++ 版）

[English](./text-to-speech.md)

CoreS3 の C++ ホストおよび [CoreS3 C++ MOD SDK](../../../../sdk/README.md) では、ホスト内蔵のかな合成、辞書付きのオフライン日本語合成、外部サーバーを使うリモート TTS がそれぞれ独立した API として提供されています。入力文字列（かな・漢字）、ネットワークの有無、音質要件に応じて使い分けてください。

## 利用できる音声合成経路

| 方式 | ヘッダー / API | 入力 | 出力 PCM | ネットワーク | 備考 |
| --- | --- | --- | --- | --- | --- |
| 内蔵かな合成 | [`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp)（`ctx.audio.say` / `AudioLease::startSay`） | UTF-8 かな（最大 4,096 B） | 24 kHz モノラル（`FormantTTS` / `jtts`） | 不要 | ホスト常備。漢字の読み変換は非対応 |
| オフライン日本語（漢字対応） | [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp)（`speakJapanese` / `StackchanVoice`）、[`stackchan_voice_tts.hpp`](../../../../sdk/providers/include/stackchan/stackchan_voice_tts.hpp)（`StackchanVoiceTTS`） | UTF-8 日本語または生 `koe`（最大 2,047 B） | 8 kHz または 24 kHz モノラル | 不要 | `voice_dict` パーティションを使用。歌唱も可（[stackchan-voice](./stackchan-voice.md)） |
| VOICEVOX | [`voicevox.hpp`](../../../../sdk/providers/include/stackchan/voicevox.hpp)（`voicevox::VoicevoxTTS`） | UTF-8 テキスト（最大 1,024 B） | 24 kHz モノラル WAV ストリーム | LAN / HTTP | `/audio_query` と `/synthesis` を呼び出し |
| OpenAI Speech | [`openai_speech_tts.hpp`](../../../../sdk/providers/include/stackchan/openai_speech_tts.hpp)（`OpenAISpeechTTS`） | UTF-8 テキスト（最大 4,096 UTF-16 単位） | 24 kHz モノラル生 PCM | インターネット / HTTPS | 既定モデル `tts-1`、話者 `alloy` |
| Windows TTS ブリッジ | [`windows_tts.hpp`](../../../../sdk/providers/include/stackchan/windows_tts.hpp)（`WindowsTts`） | UTF-8 テキスト（最大 3,000 B） | 16 kHz モノラル生 PCM | LAN / HTTP(S) | `POST text/plain; charset=utf-8` |

> 通常のC++ホストは従来の `FormantTTS` を使います。
> `STACKCHAN_ENABLE_LOCAL_TTS=ON` でビルドしたCoreS3開発用ホストでは
> `tts.type` に `kome-min`、`kome`、`mame` を指定でき、`ctx.audio.say()`
> と `AudioLease::startSay()` に反映します。未指定の場合は従来の `FormantTTS` を使います。
> Kome min は明示選択が必要です。Kome と Mame は実験的な選択肢で、音切れが起こることがあります。
> 必要なSDモデルが再生前に利用できない場合は従来の合成エンジンに戻ります。
> 明示的な `LocalSpeech` 呼び出しは利用不可を返します。
> CoreS3で明示的にモデルを再生する場合は、音声出力を確保した後、モデルの開始前に
> `ctx.audio.speaker.runtime.preparePlayback(24000)` を呼び出します。PCMは生成・送信せず、
> 出力資源だけを先に確保します。利用不可などの失敗時はリースを解放します。
> モデルの準備とビルドは[オフライン音声合成モデル](../../../../core/local_tts/README.md)
> を参照してください。全体の音量は従来どおり `tts.volume` で設定します。

## オフライン音声合成を使う

### 1. 内蔵かな合成（`ctx.audio.say` / `AudioLease`）

短いかな文を同期的に読み上げる場合は `ctx.audio.say()` を使います。再生中に他の処理を進めたい場合は `AudioChannel::speech` のリースを取得して `startSay()` を呼び、`Mod::onSpeechEnded` で完了を受け取ります。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speech;

Status setup(StackchanContext& ctx) {
    // 同期かな合成（FormantTTS / jtts）
    auto sync = ctx.audio.say("こんにちは");
    if (sync.isErr())
        return sync;

    // 非同期かな合成（完了は onSpeechEnded で通知）
    auto lease = ctx.audio.acquire(AudioChannel::speech);
    if (lease.isErr())
        return Status::err(lease.error());
    speech = lease.value();
    auto op = speech.startSay("すたっくちゃんです");
    return op.isOk() ? Status::ok({}) : Status::err(op.error());
}

Status onSpeechEnded(StackchanContext& ctx, SpeechEnded ended) {
    if (ended.reason != SpeechEndReason::completed)
        ctx.showBalloon("発話に失敗しました");
    return speech.close();
}

Status close(StackchanContext&) {
    return speech.close();
}

constexpr Mod mod{.onContextCreated = setup, .onClose = close, .onSpeechEnded = onSpeechEnded};
} // namespace
STACKCHAN_MOD(mod)
```

`AudioChannel::speech` の再生中、`AudioChannel::media` で再生中の音声がある場合は自動で一時停止し、発話終了後に再開します（[`audio_channels.cpp`](../../../../runtime/audio_channels.cpp)）。

### 2. 漢字を含むオフライン日本語（`speakJapanese`）

漢字交じりの日本語を読み上げるには、[`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp) の `stackchan::voice::speakJapanese()` を使います。

```cpp
#include "stackchan/koe.hpp"

stackchan::Status setup(stackchan::StackchanContext& ctx) {
    return stackchan::voice::speakJapanese(ctx.audio.speaker, "こんにちは、スタックチャンです。");
}
```

話速・声種（`normal` / `cute`）の指定、`StackchanVoiceTTS`、歌唱の記法は [stackchan-voice ガイド](./stackchan-voice.md) を参照してください。

## リモート TTS プロバイダーを使う

リモート TTS プロバイダーはいずれも `stackchan::voice::TTS` インターフェースを実装しており、`open()` → `write()` → `endInput()` → `output().read()` → `close()` の手順で PCM を読み出します。Wasm3 の MOD は 1 イベントあたり 2,000,000 単位のガス上限があるため（[`mod_loader.cpp`](../../components/mod_loader/mod_loader.cpp)）、1 回のイベント内で発話全体の PCM を読み切らず、`Mod::onTimer`（`ctx.lifecycle.schedule(1)`）ごとに最大 960 サンプルずつ転送します。完了時・失敗時・`Mod::onClose` 時には必ず `Synthesis*` と `ctx.audio.speaker.runtime` を解放してください（会話全体のステートマシン実装は [`ai_conversation/ptt/mode.hpp`](../../../../packages/examples/ai_conversation/ptt/mode.hpp) を参照）。

### VOICEVOX エンジン（`VoicevoxTTS`）

同一ネットワーク上で `voicevox_engine` を起動し（例: `http://192.168.1.10:50021`）、CoreS3 を Wi-Fi 接続した状態で顔画面をタップすると、1 タイマーイベントあたり最大 960 サンプルずつ 24 kHz モノラル WAV を再生します。

```cpp
#include "stackchan/mod.hpp"
#include "stackchan/voicevox.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;

voicevox::VoicevoxTTS tts("http://192.168.1.10:50021", 1); // 話者 ID = 1
MonoPcm<960> pcm{24000, {}};
Synthesis* synth{};
bool audioAcquired{};

Status finish(StackchanContext& ctx, bool drain) {
    ctx.lifecycle.cancelTimer();
    auto status = Status::ok({});
    if (audioAcquired) {
        auto& audio = ctx.audio.speaker.runtime;
        if (drain) {
            auto drained = audio.drainPlayback();
            auto released = audio.release();
            status = drained.isErr() ? drained : released;
        } else {
            status = audio.abortPlayback();
        }
        audioAcquired = false;
    }
    if (synth) {
        synth->close();
        synth = nullptr;
    }
    return status;
}

Status startVoicevox(StackchanContext& ctx, Text text) {
    if (synth || audioAcquired)
        return Status::ok({});
    auto net = ctx.connectivity.network();
    if (net.isErr() || net.value() != NetworkState::connected)
        return Status::err(SC_UNAVAILABLE);
    auto opened = tts.open({"default", {24000, 1}, {}});
    if (opened.isErr())
        return Status::err(SC_IO);
    synth = opened.value();
    if (synth->write(text).isErr() || synth->endInput().isErr()) {
        finish(ctx, false);
        return Status::err(SC_IO);
    }
    if (auto acquired = ctx.audio.speaker.runtime.acquire({250, 24000}); acquired.isErr()) {
        finish(ctx, false);
        return acquired;
    }
    audioAcquired = true;
    if (auto scheduled = ctx.lifecycle.schedule(1); scheduled.isErr()) {
        finish(ctx, false);
        return scheduled;
    }
    return Status::ok({});
}

Status onTouch(StackchanContext& ctx) {
    if (startVoicevox(ctx, "こんにちは").isErr())
        return ctx.showBalloon("VOICEVOX に失敗しました");
    return Status::ok({});
}

Status onTimer(StackchanContext& ctx) {
    if (!synth)
        return Status::ok({});
    auto n = synth->output().read(pcm.samples, 960);
    if (n.isErr()) {
        finish(ctx, false);
        return ctx.showBalloon("VOICEVOX 読込に失敗しました");
    }
    if (!n.value()) {
        if (finish(ctx, true).isErr())
            return ctx.showBalloon("音声解放に失敗しました");
        return Status::ok({});
    }
    if (ctx.audio.speaker.write(pcm, n.value()).isErr() || ctx.lifecycle.schedule(1).isErr()) {
        finish(ctx, false);
        return ctx.showBalloon("再生に失敗しました");
    }
    return Status::ok({});
}

Status onClose(StackchanContext& ctx) {
    return finish(ctx, false);
}

constexpr Mod mod{.onTouchEnded = onTouch, .onClose = onClose, .onTimer = onTimer};
} // namespace
STACKCHAN_MOD(mod)
```

`Options::voice` に `"3"` のような数字文字列を渡すと既定の話者 ID を上書きできます。`VoicevoxTTS` は 24 kHz / 16 bit モノラル PCM WAV のみを受け付け、入力テキスト上限は 1,024 バイト、`/audio_query` の応答上限は 16 KiB です。

### OpenAI Speech（`OpenAISpeechTTS`）と Windows TTS（`WindowsTts`）

同じタイマー分割の再生パターンで他の同梱プロバイダーも利用できます。

- **`OpenAISpeechTTS`**（[`openai_speech_tts.hpp`](../../../../sdk/providers/include/stackchan/openai_speech_tts.hpp)）: `OpenAISpeechTTS(apiKey, "tts-1", "https://api.openai.com/v1/audio/speech")` で生成します（`apiKey` は NVS の `ai.token` から読み込みます）。フォーマットは `{24000, 1}`、話者は `"alloy"` 等を指定します。1 要求の上限は 4,096 UTF-16 コード単位です。
- **`WindowsTts`**（[`windows_tts.hpp`](../../../../sdk/providers/include/stackchan/windows_tts.hpp)）: `WindowsTts("http://<host>/tts")` で生成し、フォーマット `{16000, 1}`、話者 `"default"` または `"Microsoft Haruka Desktop"` で開きます。`text/plain; charset=utf-8`（最大 3,000 UTF-8 バイト）を送信し、16 kHz モノラル s16le PCM を受信します。

## 非対応の機能と代替手段

Moddable JS 版の TTS 手順のうち、以下は C++ CoreS3 版には組み込まれていません。

| Moddable JS 版の機能 | C++ CoreS3 版の状況 | 代替手段 |
| --- | --- | --- |
| 事前生成 WAV パイプライン（`speeches.js`、`npm run generate-speech-*`） | 未提供 | 定型文は `ctx.audio.say()` / `speakJapanese()` を使うか、512 KiB の Wasm メモリ内に収まる小規模な `int16_t` PCM 配列を埋め込むか、HTTP サーバーから配信する |
| Google Cloud TTS / Coqui AI TTS | 同梱プロバイダーなし | `Http` と `HttpPcmBody` を使って独自の `stackchan::voice::TTS` アダプターを実装する（[アダプター実装ガイド](./stackchan-voice-adapters.md)） |
| ElevenLabs TTS | 同梱 `TTS` クラスなし | ホスト HTTP ABI は `Http::Credential::elevenLabsKey` で `xi-api-key` ヘッダー送信に対応しているため（[`http_auth_abi.h`](../../../../abi/include/stackchan/http_auth_abi.h)）、MOD 側で独自 `TTS` アダプターを実装できる |
| オフライン sanoTTS-jp | 非対応 | `StackchanVoice` / `StackchanVoiceTTS` またはリモート TTS を使用する（[sanoTTS-jp の対応状況](./sanotts_ja.md)） |

## ビルドと確認手順

`firmware/` ディレクトリから MOD をビルドして書き込みます。

```sh
python3 ports/esp_idf/tools/mod.py build path/to/mod.cpp --std c++20 -o tts_test.scmod
python3 ports/esp_idf/tools/mod.py install tts_test.scmod --port PORT
```

実機での確認ポイント:

1. **音量確認**: 初期 MOD の音量設定で音が出ることを確認します（`tts.volume` の既定値は `10`%）。
2. **内蔵かな合成**: Wi-Fi 未接続状態で `ctx.audio.say("こんにちは")` が発話し、口が連動して動くことを確認します。
3. **漢字読み上げ**: `speakJapanese()` が `SC_OK` で完了することを確認します（`SC_IO` になる場合は `firmware.py setup` で `voice_dict` が書き込まれているか確認してください）。
4. **リモート TTS**: `ctx.connectivity.network()` が `NetworkState::connected` であることを確認してから `VoicevoxTTS` / `OpenAISpeechTTS` / `WindowsTts` を呼び出し、再生終了後に `audio.release()` が成功することを確認します。
