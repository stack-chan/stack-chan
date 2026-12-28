# Android USB Audio Dock（CoreS3 C++ ホスト）

CoreS3 向け C++ ホストは、USB Serial/JTAG（CDC）経路で Android 端末と音声・状態・承認イベントをやり取りする **USB Audio Dock** 機能を標準ビルドに内蔵しています。CoreS3 側では Moddable 版のような専用 manifest やビルド構成の切り替えは不要で、対応する C++ MOD（[`dock_bridge`](../../../../packages/examples/dock_bridge/mod.cpp) など）を導入することで機能を有効化できます。

ただし、CoreS3 に MOD を導入して Android 端末と USB 接続しただけでは動作しません。実際に利用するには、USB ホスト対応の Android 端末、データ通信対応 USB ケーブル、および本リポジトリとは別に用意する **USB CDC Wire Protocol v2 対応の Android アプリ** が必要です。

USB 接続中は USB Serial/JTAG ポートをバイナリフレーム通信に占有するため、同じポートへシリアルモニタを接続しないでください。

## 導入と操作

### 1. Android アプリの準備

本リポジトリには共有契約テストベクター（[`firmware/vendor/stack-chan-dock/contracts/usb-cdc-v2/`](../../../../vendor/stack-chan-dock/contracts/usb-cdc-v2/test-vectors.json)、上流記録は [`VENDOR_SOURCE.json`](../../../../vendor/stack-chan-dock/VENDOR_SOURCE.json)）のみを収録しており、Android アプリ本体は含まれていません。会話制御・承認・タスク表示まで使う場合は、Wire Protocol v2 に加えて EVENT capability bit 10 および `stackchan.event.v1` に対応したアプリが必要です。

Android アプリには、上流リポジトリの **ｽﾀｯｸﾁｬﾝ Android Local Voice Dock App** を利用できます（本 C++ ホストとの組み合わせですべての拡張機能の動作を保証するものではありません）。詳しい導入手順は [ｽﾀｯｸﾁｬﾝ Android Local Voice Dock App README](https://github.com/meganetaaan/stack-chan-dock/blob/develop/apps/android-local-voice/README.md) を参照し、事前に次を済ませておきます。

1. [依存物一覧（`app/libs/README.md`）](https://github.com/meganetaaan/stack-chan-dock/blob/develop/apps/android-local-voice/app/libs/README.md)に従い、Piper Plus AAR に加えて Pocket 用 `onnx-irodori-isolated.aar` などの必須 AAR と `.so` を手動で準備する。これらは Gradle で自動取得されず、一部のカスタムバイナリは上流で配布されていないため、入手・準備できない場合は Android アプリをビルドできない。
2. **Android Studio** で Android アプリをビルドして Android 端末にインストールし、アプリを起動する。

> **注意:** 上流 README にあるファームウェア書き込み手順（専用 manifest と `npm` を使う手順）は別ファームウェア向けのため実行しないでください。CoreS3 側には次の C++ ホストと `dock_bridge` を使用します。

### 2. CoreS3 への導入

あらかじめ C++ ホストを実機へ導入し、初期 MOD で必要に応じて音量（`tts.volume`）などの基本設定を済ませておきます（導入手順は [ホストの説明](../../README_ja.md) および [SDK の手順](../../../../sdk/README.md) を参照）。

リポジトリルートから `firmware/` へ移動し、`dock_bridge` サンプルをビルドして実機へ書き込みます。`PORT` は接続先のシリアルポート（Linux は `/dev/ttyACM0`、Windows は `COM6` など）に置き換えてください。

```sh
cd firmware
python3 ports/esp_idf/tools/mod.py build packages/examples/dock_bridge/mod.cpp --std c++20 -o dock_bridge.scmod
python3 ports/esp_idf/tools/mod.py install dock_bridge.scmod --port PORT
```

### 3. 接続と操作

書き込みと再起動の完了後、CoreS3 を PC から外してデータ通信対応 USB ケーブルで Android 端末と接続します。起動した Android アプリで USB の利用を許可し、**「設定」→「ｽﾀｯｸﾁｬﾝの接続」** から接続したうえで、上流 README に沿って端末上のセットアップを完了してください。

- **Drawer 操作**: 「Dock会話」トグルをタップして会話を開始・停止します。
- **頭部スワイプ（Si12T タッチパネル搭載機）**: 頭上を前方向へスワイプ（`SC_FORWARD_SWIPE`）すると開始、後ろ方向へスワイプ（`SC_BACKWARD_SWIPE`）すると停止を要求します。

## ホスト構成と MOD 境界

C++ ホストは、通常起動時には USB Serial/JTAG 割り込みドライバを導入せず、MOD から Dock が有効化された時点で初めてポートを切り替えます。実装は次の 3 層に分かれています。

| 層 | 主なソース | 責務 |
| --- | --- | --- |
| トランスポートと表示連携 | [stackchan_usb_dock.cpp](../../target/stackchan_usb_dock.cpp) / [stackchan_approval_view.hpp](../../target/stackchan_approval_view.hpp) | PSRAM 上への `Active` 確保、USB Serial/JTAG ドライバ導入（TX 2,048 bytes / RX 8,192 bytes）、`esp_log_set_vprintf` の抑止、SOF 接続監視、1.5 秒の送信停滞検出、承認画面の描画とタップ処理 |
| Wire Protocol v2 とメディア | [usb_audio.cpp](../../components/usb_audio/usb_audio.cpp) / [usb_audio_wire.hpp](../../../../runtime/stackchan/usb_audio_wire.hpp) | フレーム解析、IEEE CRC32、マイク/スピーカーセッション、credit 管理、字幕キュー（最大 16 件） |
| アプリケーションイベント | [remote_conversation.hpp](../../../../runtime/remote_conversation.hpp) / [remote_session.hpp](../../../../core/conversation/remote_session.hpp) / [approval_queue.hpp](../../../../core/conversation/approval_queue.hpp) | `stackchan.event.v1` JSON の分割送受信（最大 64 KiB、4 スロット）、会話要求の再送（2 秒間隔・10 秒タイムアウト）、承認キュー（最大 32 件・合計 64 KiB）、`task.status` の保持 |

MOD へ公開される API は [mod.hpp](../../../../sdk/core/include/stackchan/mod.hpp) の `ctx.conversation.remoteSession` と [usb_audio.hpp](../../../../sdk/core/include/stackchan/usb_audio.hpp) の `stackchan::usb::AudioDock` です。

- `remoteSession.activate()`: リモート会話制御と承認画面を有効にして Dock を開始します（音声のみ使う場合は低層の `AudioDock::start()`）。
- `AudioDock::poll()`: USB 送受信・会話再送・承認画面更新・状態バッジ反映を 1 ステップ進めます。MOD 側のタイマーで周期呼び出しが必要です（`dock_bridge` では有効時に 1 ms 間隔）。
- `remoteSession.requestStart()` / `requestStop()` / `status()`: 会話制御を要求し、`sc_remote_status`（`state`、`transport`、`request_id`、`error`）を取得します。
  - `state`: `0=standby`, `1=connecting`, `2=listening`, `3=recognizing`, `4=speaking`, `5=blocked`
  - `transport`: `0=disconnected`, `1=ready`, `2=unsupported`（EVENT 未対応の接続先へ要求すると即座に `blocked` になります）
- `remoteSession.deactivate()`: 進行中の音声を中断し、直前に会話要求があれば `conversation.stop` を送信します。応答またはタイムアウトまで専用タスク `dock-stop` で待機したうえでドライバとログ設定を元に戻します。

## 通信プロトコル・音声・画面表示

### Wire Protocol v2 と能力交渉

フレームは little-endian で、20 バイトヘッダ（magic `0x5343`、version `2`、frame type `0..6`、flags、stream ID、sequence、sample rate、payload length 最大 4,096 bytes）の後ろに payload と IEEE CRC32（4 bytes）を続けます。version 1 との互換性はありません。

`HELLO_ACK` で広告する capability bit は次のとおりです。

- 基本機能: bit 0（マイク PCM）、bit 1（スピーカー PCM）、bit 2（credit）、bit 3/4/5（8/16/24 kHz）、bit 9（stream ID、必須）
- 表示機能（字幕・状態ポート有効時）: bit 6（字幕）、bit 8（status icon）、bit 11（拡張 status）
- EVENT 機能（`remoteSession.activate()` 時）: bit 10（EVENT）。双方が bit 10 を広告した場合だけ `transport` が `ready` になります。

`HELLO` 受信時はセッション・credit・字幕・状態を初期化します。USB 切断（`usb_serial_jtag_is_connected()` が偽）または 1.5 秒以上の送信停滞でも `Dock::reset()` を実行し、タスク表示や承認返信待ちを初期化します。

### 音声経路と音量

- **マイク**: 16 kHz / 16-bit little-endian / モノラルを 20 ms（640 bytes）単位で送信します。
- **スピーカー**: 8 kHz / 16 kHz / 24 kHz のモノラル PCM を受け付けます。初期 credit は合意した最大 payload（最大 4,096 bytes）で、PCM を出力へ書き込むたびに同じバイト数の `SPEAKER_CREDIT` を返却します。
- **物理オーディオの排他と音量**: `ModAudioChannels::DockPort` 経由で [cores3_audio.cpp](../../components/voice/cores3_audio.cpp) を予算 300 ms / 12,288 bytes で確保し、NVS の `tts.volume`（未保存時は既定 10%）を適用します。Dock がオーディオを保持している間、他の TTS やメディア再生は `SC_BUSY` を返します。

### 字幕・口パク・バッジ・承認画面

- **字幕**: `SPEAKER_TEXT`（1〜1,024 bytes の UTF-8、最大 16 件までキュー可能）を対応する PCM の出力時に最大 2 行へ整形し、吹き出しとして表示します（[usb_caption.hpp](../../../../core/conversation/usb_caption.hpp) / [stackchan_usb_caption.hpp](../../target/stackchan_usb_caption.hpp)）。
- **口パク**: [usb_mouth.hpp](../../../../core/conversation/usb_mouth.hpp) が受信 PCM の RMS を 0〜10（0.1 刻み）に量子化し、125 ms 間隔で口の開きへ反映します。再生終了または中断で解除されます。
- **ステータス / タスクバッジ**: [stackchan_task_badge.hpp](../../main/stackchan_task_badge.hpp) により、画面右上（`x=284, y=8..36`）に `RECOGNIZING` / `CONNECTING` / `SPEAKING` / `LISTENING` / `ERROR` の状態バッジ、その左隣（`x=252, y=8..36`）に `task.status=running` の青色スピナーを表示します。
- **承認画面**: `approval.request`（`kind`: `command` または `fileChange`）を受信すると、フルスクリーンの承認 UI（[stackchan_approval_view.hpp](../../target/stackchan_approval_view.hpp)）を開きます。最初の画面描画が完了した後に `approval.presented` を送信し、OK/NG タップで `approval.response`（`approve` / `decline`）を 2 秒間隔で再送します。`approval.suspended` / `approval.resolved` にも追従します。

対応する `stackchan.event.v1` メッセージは `conversation.start`、`conversation.stop`、`conversation.result`、`approval.request`、`approval.resolved`、`approval.suspended`、`approval.presented`、`approval.response`、`task.status` です。

## 非対応機能と制限事項

- **Android アプリ本体は本リポジトリに未収録**: Android 側の導入・接続手順は「[導入と操作](#導入と操作)」を参照してください。
- **頭上タッチによる PTT（押して話す）は未対応**: `ptt.start` / `ptt.finish` / `ptt.cancel` および capability bit 12 は C++ ホスト・`dock_bridge` のどちらにも実装されていません。頭上タッチパネルでは前後スワイプによる自動会話の開始・停止のみ行えます。押して話す音声対話が必要な場合は、Wi-Fi 経由で動作する [`ai_conversation`](../../../../packages/examples/ai_conversation/mod.cpp) サンプルの PTT モードを使用してください。
- **Realtime API の function tool 中継は未対応**: `session.update` の送信や `stackchan_session_update_id` によるツール呼び出し実行には対応していません。C++ の `RemoteControl` は会話制御・承認・タスク状態のみを扱います。
- **無音診断ビルドや PC 側トレース再生スクリプトは未収録**: 共有契約ベクターは [`firmware/vendor/stack-chan-dock/contracts/usb-cdc-v2/`](../../../../vendor/stack-chan-dock/contracts/usb-cdc-v2/test-vectors.json) にありますが、Moddable 版の `manifest_android_usb_audio_diagnostics.json` や `usb-audio-diagnostics.py` に相当する C++ 向けツールは含まれていません。
- **USB コンソールとの排他**: Dock 稼働中は USB Serial/JTAG をバイナリ通信が占有するため、通常ログや `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE` のシリアル入力は停止します。`dock_bridge` は起動時に `remoteSession.activate()` を呼ぶため、稼働中はシリアルログやタッチコンソールコマンド（`proof 0 0` 等）を使用できません。

## 確認方法

### ホストと MOD のビルド確認（実機不要）

リポジトリルートから `firmware/ports/esp_idf` へ移動し、ESP-IDF 6.1 環境でホストと依存境界を確認します。

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tests/host_components.py build
```

続けて `firmware/` へ戻り（リポジトリルート起点なら `cd firmware`）、`dock_bridge.scmod` がビルドできることを確認します（配布アーカイブの検証では、`firmware/ports/esp_idf` で `build/dist/` に `mod-sdk.zip` と `cores3-host.zip` を作成後、`python ../../sdk/tests/standalone.py build/dist` が `dock_bridge` を含む全サンプルのビルドを検査します）。

```sh
cd ../..
python3 ports/esp_idf/tools/mod.py build packages/examples/dock_bridge/mod.cpp --std c++20 -o dock_bridge.scmod
```

### 実機での動作確認

「[導入と操作](#導入と操作)」に沿って Android アプリと接続ケーブルを用意し、次を確認します。

1. `firmware/` から `python3 ports/esp_idf/tools/mod.py install dock_bridge.scmod --port PORT` を実行し、`Booted mod_a, generation ...`（または `mod_b`）の表示を確認します。
2. CoreS3 を PC から外して Android 端末へ接続し、起動した Android アプリ側で USB 利用許可と「設定」→「ｽﾀｯｸﾁｬﾝの接続」からの接続、および端末上のセットアップを完了します。
3. Drawer の「Dock会話」または頭部前後スワイプで会話の開始・停止を操作し、マイク収音・スピーカー再生・字幕吹き出し・口パク・右上の状態バッジが連動することを確認します。
4. 承認要求やバックグラウンドタスクを発生させ、承認画面での詳細切替・OK/NG 応答および青色タスクスピナーの表示・消去を確認します。

> **描画 CRC 検査（`proof 0 0`）について:** `dock_bridge` 稼働中は USB Serial/JTAG を占有してシリアルコンソールを使用できないため、`usb-media`、`usb-caption`、`usb-approval`、`usb-task` の CRC を `proof 0 0` で採取する場合は、Dock の有効化・解除（`deactivate()`）を切り替えられる試験用 MOD で Dock 停止後に実行してください（[hardware-test_ja.md](hardware-test_ja.md) および [rendering-performance.md](rendering-performance.md) を参照）。
