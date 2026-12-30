# CoreS3 C++ 版ドキュメント一覧

[English](./README.md)

M5Stack CoreS3 / M5StackChan CoreS3 向けの ESP-IDF 6.1 C++ ホストと WebAssembly MOD 開発に関する資料をまとめています。ポートの概要は [CoreS3 向け C++ ホスト](../README_ja.md)、配布 SDK を使ったサンプルのビルドと導入は [C++ MOD SDK](../../../sdk/README.md) を参照してください。

## 環境構築・書き込み・設定 (`setup/`)

- [環境構築](./setup/getting-started_ja.md) ([English](./setup/getting-started.md))
- [ビルドと書き込み](./setup/flashing-firmware_ja.md) ([English](./setup/flashing-firmware.md))
- [Web ブラウザーからの書き込み可否と代替手順](./setup/flashing-firmware-web_ja.md) ([English](./setup/flashing-firmware-web.md))
- [本体設定と Web ブラウザーからの BLE 設定](./setup/setting-preferences-web_ja.md) ([English](./setup/setting-preferences-web.md))

## MOD 開発 (`mod/`)

- [MOD 実装ガイド](./mod/implementation-guide_ja.md) ([English](./mod/implementation-guide.md))
- [MOD SDK・ABI 概要](./mod/api_ja.md) ([English](./mod/api.md))
- [ローカライズ](./mod/localization_ja.md) ([English](./mod/localization.md))
- [ローカルピア通信](./mod/local-peer-communication_ja.md) ([English](./mod/local-peer-communication.md))
- [ミニアプリ](./mod/mini-apps_ja.md)

## 音声・TTS・AI (`voice/`)

- [音声合成（TTS）の使い方](./voice/text-to-speech_ja.md) ([English](./voice/text-to-speech.md))
- [`stackchan-voice` オフライン日本語音声合成 (English)](./voice/stackchan-voice.md)
- [sanoTTS-jp の対応状況（非対応）](./voice/sanotts_ja.md)
- [音声会話クイックスタート (English)](./voice/voice-quickstart.md)
- [STT・TTS アダプター実装ガイド](./voice/stackchan-voice-adapters.md)
- [AI ツール実行と MCP (English)](./voice/ai-tools.md)

## ホスト内部・ハードウェア・描画 (`host/`)

- [Android USB Audio Dock](./host/android-usb-audio.md)
- [M5StackChan CoreS3 スモークチェック (English)](./host/m5stackchan-cores3-smoke.md)
- [実機テストの手順](./host/hardware-test_ja.md) ([English](./host/hardware-test.md))
- [描画アーキテクチャとパフォーマンス検証 (English)](./host/rendering-performance.md)
- [CoreS3 での SD カードからの MOD 読み込み (English)](./host/sd-files.md)
- [画像顔と ImageAvatarPack (English)](./host/image-face.md)

## 関連資料

- [パーティション構成 (`partitions.csv`)](../partitions.csv)
- [外部サーボドライバー設定 (`external-servos.md`)](../components/robot_io/external-servos.md)
- [Moddable (JavaScript) 版ドキュメント](../../moddable/docs/README_ja.md)

## 今後の裏取り・整備対象

初回ドキュメント一式の整備後に残っている確認事項（JS 版に個別 README がある領域）は次の4分類です。必要に応じて実機確認とあわせて既存資料へ反映します。

- **ベンチマーク・試験手順**: 描画ベンチマーク、HTTP/Web Radio 計測、UI・MCP・会話テストの C++ 側再現手順
- **ホスト機能・ライセンス出典**: `ai` / `connectivity` / `realtime-conversation` / `wakeword-wakenet` の個別解説要否と、フォント・手アセット・依存の出典照合
- **サンプル MOD 別の手順**: `firmware/packages/examples/` 各例の操作・制約、および未収録例（`dock_rtc`, `muse_conversation`）の案内
- **JS 固有ツール**: `scripts/` / `tools/` / `typings/` は SDK と C++ ホスト手順で代替できるかを確認し、JS 専用は対象外とする
