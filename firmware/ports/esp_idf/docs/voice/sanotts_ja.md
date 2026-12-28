# CoreS3 C++ 版における sanoTTS-jp の対応状況

CoreS3 向け C++ ホスト（[`firmware/ports/esp_idf`](../../README.md)）および [CoreS3 C++ MOD SDK](../../../../sdk/README.md) では、**sanoTTS-jp は非対応**です。

## 現在の実装と制限

C++ 版のソースコードおよびパーティション構成は、sanoTTS-jp のモデル配置と推論を含んでいません。

- **パーティション構成**: [`partitions.csv`](../../partitions.csv) は `nvs`（16 KiB）、`phy_init`（4 KiB）、`factory`（4 MiB）、`mod_a`（512 KiB）、`mod_b`（512 KiB）、`voice_dict`（2 MiB）のみで構成されており、sanoTTS-jp 専用のモデルパーティションは割り当てられていません。
- **ホストおよび SDK**: [`CMakeLists.txt`](../../CMakeLists.txt) は `vendor/sanotts-jp/` をリンクせず、`firmware/sdk/` にも sanoTTS-jp 用の `TTS` プロバイダーヘッダーは含まれていません。
- **`tts.type = "sanotts"` 設定時の挙動**:
  - サンプル MOD [`ai_conversation/ptt/mode.hpp`](../../../../packages/examples/ai_conversation/ptt/mode.hpp) は NVS の `tts.type` が `"sanotts"` かどうかを参照しますが、一致した場合は sanoTTS-jp ではなく内製の `StackchanVoiceTTS` にフォールバックします（[`ai_conversation/ptt/speech.hpp`](../../../../packages/examples/ai_conversation/ptt/speech.hpp)）。
  - `ctx.audio.say()` は C++ ホスト内蔵の `FormantTTS`（`jtts`）固定であり、`tts.type` の設定では切り替わりません。

## 代替手段

目的に応じて以下の経路を選択してください。

| 目的 | 推奨する代替手段 | 参照先 |
| --- | --- | --- |
| オフライン日本語合成（漢字読み対応・24 kHz） | `StackchanVoice` / `StackchanVoiceTTS`（`voice_dict` 辞書を使用、歌唱にも対応） | [stackchan-voice ガイド](./stackchan-voice.md) |
| オフラインかな合成（辞書不要） | `ctx.audio.say()` / `AudioLease::startSay()`（`FormantTTS` / `jtts`） | [音声合成（TTS）の使い方](./text-to-speech_ja.md) |
| 高品質・クラウド / LAN 音声合成 | `OpenAISpeechTTS`、`VoicevoxTTS`、`WindowsTts` | [音声合成（TTS）の使い方](./text-to-speech_ja.md) |
| CoreS3 実機で sanoTTS-jp 自体を使う | Moddable JS 版の専用ホストとモデルインストーラーを利用する | [Moddable 版 sanoTTS-jp ガイド](../../../moddable/docs/voice/sanotts_ja.md) |

> C++ ホストと Moddable JS 版ホストはパーティション構成が異なるため、直接のファームウェア更新はできません。切り替える場合は対象ポートの初期導入手順に従ってください（[`sdk/README.md`](../../../../sdk/README.md)）。

## sanoTTS-jp モデルの利用条件（参考）

本リポジトリの `firmware/vendor/sanotts-jp/` にはモデル仕様とライセンス文書が同梱されています。将来的に C++ へ移植する場合や、Moddable 版でモデルを取得・再配布する場合は、事前に以下を確認してください。

- 本モデルの音声合成には、フリー素材キャラクター「つくよみちゃん」（© 夢前黎）の音声コーパス由来の学習成果物が含まれます。
- **ライセンスと帰属表示**: モデルには sanoTTS-jp Model License 1.0 が適用されます（MIT ライセンスではありません）。再配布時は [LICENSE-MODEL.md](../../../../vendor/sanotts-jp/LICENSE-MODEL.md)、[NOTICE.md](../../../../vendor/sanotts-jp/NOTICE.md)、[LICENSE-APACHE-2.0.txt](../../../../vendor/sanotts-jp/LICENSE-APACHE-2.0.txt) を添付し、コーパス由来部分の利用規約を明示してください。
- **出力音声の禁止用途**: 人を批判・攻撃する目的、特定の政治的立場・宗教・思想への賛否を呼びかける目的、刺激の強い表現をゾーニングなしで公開する目的、および生成音声を再利用可能な素材として第三者に提供することは禁止されています。
- モデルの仕様・制約の詳細は [MODEL_CARD.md](../../../../vendor/sanotts-jp/MODEL_CARD.md) を参照してください。

## 構成とフォールバックの確認方法

1. **パーティション確認**: [`partitions.csv`](../../partitions.csv) に `voice_dict`（`0x42`, `2M`）のみがあり sanoTTS 領域がないことを確認します。
2. **フォールバック動作確認**: 「押して話す」（PTT）は STT（Whisper）と LLM（OpenAI Responses）に Wi-Fi 接続および NVS の `ai.token` を、フォールバック再生に `voice_dict` 辞書パーティションを必要とします（初期設定と操作手順は [音声会話クイックスタート](./voice-quickstart.md) を参照）。前提を満たした状態で `firmware/` から [`packages/examples/ai_conversation/mod.cpp`](../../../../packages/examples/ai_conversation/mod.cpp) をビルド・インストールし、NVS の `tts.type` に `"sanotts"` を設定して「押して話す」を実行すると、OpenAI Speech ではなくオフラインの `StackchanVoiceTTS` で応答が再生されます。
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
   python3 ports/esp_idf/tools/mod.py install ai.scmod --port PORT
   ```
