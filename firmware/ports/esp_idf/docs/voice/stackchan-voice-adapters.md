# C++ 版 STT・TTS アダプター実装ガイド

通常の音声会話や同梱 TTS の利用手順は [音声会話クイックスタート](./voice-quickstart.md) と [音声合成（TTS）の使い方](./text-to-speech_ja.md) を参照してください。このページは、C++ 版 CoreS3 で独自の STT・TTS プロバイダーや会話バックエンドを実装する開発者向けの契約リファレンスです。

## 対象レイヤーの整理

C++ 版では、Wasm MOD 側とホスト（ESP-IDF ネイティブ）側で音声インターフェースが分かれています。

| レイヤー | 主なヘッダー | PCM 受け渡し | 実行環境・制約 |
| --- | --- | --- | --- |
| **MOD SDK 契約** | [`sdk/core/include/stackchan/voice_contracts.hpp`](../../../../sdk/core/include/stackchan/voice_contracts.hpp) | `AudioSink`（push） / `AudioSource`（pull） | Wasm32（最大 512 KiB、例外・ヒープなし、同期呼び出し） |
| **ホスト側コンポーネント** | [`components/voice/include/stackchan/audio_runtime.hpp`](../../components/voice/include/stackchan/audio_runtime.hpp)、[`components/speech/include/stackchan/speech.hpp`](../../components/speech/include/stackchan/speech.hpp) | `AudioRuntime` / push 型 `AudioSource::connect()` | ESP-IDF C++（FreeRTOS タスク、`CoreS3Audio`、`FormantTTS`） |

## PCM 形式・所有権・バックプレッシャー

### MOD SDK 側（`voice_contracts.hpp`）

MOD 側の PCM はインターリーブされた符号付き 16 bit リトルエンディアン（`int16_t`）です。`PcmFormat{ sampleRate, channels }` が一致しない場合、自動リサンプルは行わず `Failure::Code::unsupportedCapability` を返します。

- **同期・借用バッファ**:
  - `AudioSink::write(View<int16_t>)` は呼び出し側が用意したバッファを同期的に消費し、`ProviderStatus` を返します。受け手は `write()` から戻った後にポインタを保持してはいけません。
  - `AudioSource::read(int16_t* samples, uint32_t capacity)` は **pull 型**です。呼び出し側が書き込み先バッファを渡し、実際に書き込まれたサンプル数（EOF 時は `0`）を受け取ります。
- **バックプレッシャーとキャンセル**:
  - すべての入出力は同期呼び出しのため、処理完了（または上限超過 `inputOverrun` / `resourceExhausted`）がそのままバックプレッシャーになります。
  - キャンセルは `Scope{ const bool* aborted }` で協調的に伝えます。アダプターは各ステップで `scope.cancelled()` を確認し、中断時は `Failure::Code::cancelled` を返します。
- **JS 版との違い**: MOD SDK の `AudioSource` には複数購読（最大 4 接続先）、Promise ベースの `offer`、および `preRollMs` 履歴リングは組み込まれていません。`TurnDetector::preRollMs()` の既定値も `0` です。

### ホスト側（`audio_runtime.hpp` / `speech.hpp`）

- `stackchan::voice::AudioRuntime`（実体は [`cores3_audio.cpp`](../../components/voice/cores3_audio.cpp) の `CoreS3Audio`）はマイクとスピーカーを一体でリース管理します。`acquire(MediaBudget, LevelListener)` は単一所有であり、二重取得は `Failure::device_busy` です。1 回の `read` / `write` サイズは `capacity(budget, format)` を超えられません（超過時は `Failure::resource_exhausted`）。
- ホスト内蔵 TTS 向けの `stackchan::voice::AudioSource`（[`speech.hpp`](../../components/speech/include/stackchan/speech.hpp)）は push 型で、`connect(destination, budget, consume)` に 1 つだけコンシューマーを接続できます（多重接続は `Failure::device_busy`）。`offer()` は `MediaBudget` 単位に分割して `consume` を同期呼び出しします。

## STT アダプターの契約（`STT` / `Transcription`）

```cpp
struct Transcription {
    virtual AudioSink& input() = 0;
    virtual ProviderStatus finish() = 0;
    virtual void close() = 0;
};
struct STT {
    struct Options { Text utteranceId; PcmFormat format; Callback<Transcript> onTranscript; Scope scope{}; };
    virtual ProviderResult<Transcription*> open(const Options&) = 0;
};
```

実装時の必須ルール:

1. **単一セッション管理**: `open()` はプロバイダー自身が所有する `Transcription*` を返します。既に別セッションが開いている場合は `Failure::Code::deviceBusy` を返します。
2. **形式検証と入力上限**: `open()` で対応する `sampleRate` / `channels` を検証します。`input().write()` は上限超過時に `Failure::Code::inputOverrun` を返します。
3. **確定結果の通知順序**: `finish()` は最終認識を完了し、`ProviderStatus::ok({})` を返す前に `options.onTranscript({utteranceId, text, /*final=*/true})` を呼びます。なお `Transcript::final` は認識セグメントの確定であり、会話ターンの送信確定は呼び出し側（`CascadedConversation`）の責務です。
4. **確実な解放**: `close()` は通信・作業バッファ・認証情報を解放します。

参考実装の [`WhisperSTT<MaxAudioBytes>`](../../../../sdk/providers/include/stackchan/whisper_stt.hpp)（既定 `192,000` B、上限 `192,000 + 2,560` B）は、固定長の `Http::Request` 内に multipart/form-data と RIFF/WAV ヘッダーを直接構築し、`finish()` と `close()` の両方で `Authorization` ヘッダー領域をゼロクリアしています。

## TTS アダプターの契約（`TTS` / `Synthesis`）

```cpp
struct Synthesis {
    virtual AudioSource& output() = 0;
    virtual ProviderStatus write(Text) = 0;
    virtual ProviderStatus flush() = 0;
    virtual ProviderStatus endInput() = 0;
    virtual void close() = 0;
};
struct TTS {
    struct Capabilities {
        enum class Input { segmented, streaming } input;
        enum class Output { buffered, streaming } output;
    };
    struct Options { Text voice; PcmFormat format; Scope scope{}; };
    virtual Capabilities capabilities() const = 0;
    virtual ProviderResult<Synthesis*> open(const Options&) = 0;
};
```

呼び出し順序（segmented 入力・streaming 出力の場合）:

```cpp
auto opened = tts.open({voice, {24000, 1}, scope});
if (opened.isOk()) {
    auto* s = opened.value();
    MonoPcm<960> pcm{24000, {}};
    s->write("最初の文。");
    s->flush(); // この時点までのテキストを要求開始（入力は閉じない）
    while (true) {
        auto n = s->output().read(pcm.samples, 960);
        if (n.isErr() || !n.value()) break;
        speaker.write(pcm, n.value());
    }
    s->write("次の文。");
    s->endInput(); // 残りを要求開始して入力を閉じる
    while (true) {
        auto n = s->output().read(pcm.samples, 960);
        if (n.isErr() || !n.value()) break;
        speaker.write(pcm, n.value());
    }
    speaker.runtime.drainPlayback(); // スピーカー再生完了は所有者側で待つ
    s->close();
}
```

- `write()` はテキストの受付、`flush()` / `endInput()` は合成要求の確定です。どちらもスピーカー再生完了を意味しません。
- `Synthesis` 自身はマイク・スピーカーのリースを取得しません。文分割や再生完了待ち（`drainPlayback()`）は会話層または呼び出し側で行います。
- HTTP 応答から生 s16le PCM を読み出す場合は、チャンク境界の奇数バイトを吸収する [`HttpPcmBody`](../../../../sdk/core/include/stackchan/http_pcm_body.hpp) を利用できます。

### 同梱 TTS プロバイダーの仕様比較

| プロバイダー | 入力 / 出力 | PCM 形式 | バッファ上限 | 進行中セグメント時の挙動 |
| --- | --- | --- | --- | --- |
| [`OpenAISpeechTTS`](../../../../sdk/providers/include/stackchan/openai_speech_tts.hpp) | `segmented` / `streaming` | 24 kHz mono | 4,096 UTF-16 単位（12 KiB テキスト） | `flush()` は `deviceBusy`。`write()` は上限まで受付可、`endInput()` 後の `read()` で次セグメントを送信 |
| [`StackchanVoiceTTS`](../../../../sdk/providers/include/stackchan/stackchan_voice_tts.hpp) | `segmented` / `streaming` | 24 kHz mono | 2,047 UTF-8 バイト（`SC_KOE_MAX_TEXT`） | `flush()` は `deviceBusy`。`open()`（辞書変換）と `openKoe()`（生 `koe`）を提供 |
| [`VoicevoxTTS`](../../../../sdk/providers/include/stackchan/voicevox.hpp) | `segmented` / `streaming` | 24 kHz mono WAV | 1,024 B テキスト / 16 KiB クエリ JSON | 応答読み取り中の `write()` / `flush()` は `deviceBusy` |
| [`WindowsTts`](../../../../sdk/providers/include/stackchan/windows_tts.hpp) | `segmented` / `streaming` | 16 kHz mono | 3,000 UTF-8 バイト | 応答受信中の `write()` / `flush()` は `deviceBusy` |
| ホスト [`FormantTTS`](../../components/speech/formant_tts.cpp) | ホスト push 型 | 16 / 24 kHz mono | 4,096 B テキスト / 24 文字句分割 | `flush()` 中の `write()` / `flush()` / `endInput()` は `device_busy` |
| `sanoTTS` | **非対応** | — | — | CoreS3 C++ 版には未収録（[対応状況](./sanotts_ja.md)） |

## 自作 `Agent` と画像入力の扱い

MOD SDK の `Agent`（[`voice_contracts.hpp`](../../../../sdk/core/include/stackchan/voice_contracts.hpp)）は `run(const AgentRequest&, const AgentOptions&)` のみを持ち、JS 版の `Agent.capabilities.image` に相当するメンバーはありません。

- 画像対応の有無は **`LLM::capabilities().image`** で宣言します（[`ResponsesModel`](../../../../sdk/providers/include/stackchan/responses_model.hpp) は `{image: true, tools: true}` を返します）。
- [`Vision`](../../../../sdk/core/include/stackchan/vision.hpp) は `model.capabilities().image` を検証し、非対応モデルなら撮影前に `Failure::Code::unsupportedCapability` を返します。
- 現行の [`CascadedConversation::capabilities()`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp) は `{textInput: true, imageInput: false, submitCompletion: playback, inputRoles: 1}` を返すため、`ConversationPipeline::submit()` に画像を含む `InputMessage` を渡すと送信前に `SC_UNAVAILABLE` で拒否されます。画像入力を扱う場合は、`Vision` をツールまたは独立呼び出しとして使うか（[`ai_conversation/ptt/tools.hpp`](../../../../packages/examples/ai_conversation/ptt/tools.hpp)）、`capabilities().imageInput = true` を返す独自の会話プロバイダーを実装してください。

## 確認方法

1. **MOD ビルド検査**: `firmware/` から独自アダプターを組み込んだ MOD をビルドし、Wasm 制約（例外なし・512 KiB 以内）を満たすことを確認します。
   ```sh
   python3 ports/esp_idf/tools/mod.py build path/to/adapter_mod.cpp --std c++20 -o adapter.scmod
   ```
2. **SDK 単体再現・ホスト境界検査**（フルチェックアウトが必要）: `standalone.py` には `mod-sdk.zip` と `cores3-host.zip` の**両方**を含むディレクトリが必要です。GitHub Actions の `stack-chan-cores3-cpp` アーティファクトを展開して渡すか、ESP-IDF 6.1 と `clang` / `lld` の環境で両 ZIP を `build/dist` に生成して実行します。配布版を使う場合でもローカルソースと `mod-sdk.zip` の双方から再ビルドして一致比較するため、**生成元と同一リビジョンのフルチェックアウト**に加え、wasm32 対応の `clang++` と同じバージョンの `wasm-ld` が必要です。下のローカルビルド手順は必ずフルチェックアウトのリポジトリルートからサブシェル内の `set -e` で実行し、ビルド失敗時に古い `build/default.scmod` から `package` や検査へ進まないようにします（現在のシェルは終了しません）。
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
   （ローカルビルドを行わず `stack-chan-cores3-cpp` アーティファクトを使う場合は、生成元と同一リビジョンをチェックアウトしたうえで、`firmware/` から `python3 sdk/tests/standalone.py /path/to/stack-chan-cores3-cpp`（`/path/to/stack-chan-cores3-cpp` は展開先ディレクトリに置換）のみ実行してください。`host_components.py` にはローカルの `idf.py build` が必要です。）
3. **契約チェックリスト**:
   - 未対応の `PcmFormat` で `open()` が `unsupportedCapability` を返すこと。
   - 進行中セッションに対する二重 `open()` が `deviceBusy` を返すこと。
   - 空テキストの `flush()` / `endInput()` で不要な HTTP 要求を送らないこと。
   - `scope.cancelled() == true` または `close()` 後に `write()` / `flush()` / `read()` が `cancelled` を返し、以降の再 `open()` が正常に動作すること。
