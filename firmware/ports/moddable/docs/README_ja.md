# ファームウェアドキュメント

[English](./README.md)

このディレクトリには、環境構築と書き込み手順、Host API 9 の MOD 開発資料、音声と TTS の資料、ホスト内部とハードウェアの技術資料をまとめています。

## 環境構築と書き込み (`setup/`)

- [環境構築](./setup/getting-started_ja.md) ([English](./setup/getting-started.md))
- [プログラムのビルドと書き込み](./setup/flashing-firmware_ja.md) ([English](./setup/flashing-firmware.md))
- [Webブラウザーからのファームウェア書き込み](./setup/flashing-firmware-web_ja.md) ([English](./setup/flashing-firmware-web.md))
- [Webブラウザーからの設定変更](./setup/setting-preferences-web_ja.md) ([English](./setup/setting-preferences-web.md))

## MOD 開発 (`mod/`)

- [MOD 実装ガイド (Host API 9)](./mod/implementation-guide_ja.md) ([English](./mod/implementation-guide.md))
- [ファームウェア API 概要](./mod/api_ja.md) ([English](./mod/api.md))
- [ローカライズ](./mod/localization_ja.md) ([English](./mod/localization.md))
- [ローカルピア通信](./mod/local-peer-communication_ja.md) ([English](./mod/local-peer-communication.md))
- [ミニアプリ（実験的）](./mod/mini-apps_ja.md)

## 音声・TTS (`voice/`)

- [音声合成 (TTS)](./voice/text-to-speech_ja.md) ([English](./voice/text-to-speech.md))
- [Stack-chan Voice (English)](./voice/stackchan-voice.md)
- [sanoTTS オフライン日本語音声合成](./voice/sanotts_ja.md)
- [音声パイプラインクイックスタート（ホスト・内部モジュール向け、English）](./voice/voice-quickstart.md)
- [会話用アダプターの実装ガイド（ホスト・アダプター実装者向け）](./voice/stackchan-voice-adapters.md)
- [AI ツール契約（ホスト・内部モジュール向け、English）](./voice/ai-tools.md)

## ホスト内部・ハードウェア (`host/`)

- [Android USB Audio Dock プロトコル](./host/android-usb-audio.md)
- [M5StackChan CoreS3 スモークチェック (English)](./host/m5stackchan-cores3-smoke.md)
- [実機テストをまとめて実行](./host/hardware-test_ja.md)
- [Piu UI パフォーマンス方針 (English)](./host/piu-performance-policy.md)
- [CoreS3 SD ファイルと GPIO35 共有ガード (English)](./host/sd-files.md)
- [ImageFace と ImageAvatarFace 構成 (English)](./host/image-face.md)
