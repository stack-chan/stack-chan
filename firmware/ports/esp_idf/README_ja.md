# CoreS3 向け C++ ホスト（試験版）

[English](./README.md)

CoreS3 の LCD、タッチ、音声と通信を扱い、ShapoGFX で顔と手を描画します。既存の[Moddable版](../moddable/README_ja.md)の配布経路は変わりません。GitHub Actions の「CoreS3 C++ host」で `stack-chan-cores3-cpp` をダウンロードできます。

## ドキュメント

- [ドキュメント一覧](./docs/README_ja.md) ([English](./docs/README.md))
- [環境構築](./docs/setup/getting-started_ja.md) ([English](./docs/setup/getting-started.md))
- [ビルドと書き込み](./docs/setup/flashing-firmware_ja.md) ([English](./docs/setup/flashing-firmware.md))
- [Web ブラウザーからの書き込み可否と代替手順](./docs/setup/flashing-firmware-web_ja.md) ([English](./docs/setup/flashing-firmware-web.md))
- [本体設定と Web ブラウザー設定の利用条件](./docs/setup/setting-preferences-web_ja.md) ([English](./docs/setup/setting-preferences-web.md))
- [C++ MOD 実装ガイド](./docs/mod/implementation-guide_ja.md) ([English](./docs/mod/implementation-guide.md)) — 任意の `.cpp` MOD のビルド、CoreS3 の入力（LCD タップ・顔ボタン・Power ボタン・頭部タッチ）、目的別レシピ
- [C++ MOD API リファレンス](./docs/mod/api_ja.md) ([English](./docs/mod/api.md)) — `stackchan::Mod` コールバック、`StackchanContext`、入力とタッチの使い分け、ABI v1 仕様
- [C++ MOD SDK 配布パッケージの手順とサンプル一覧](../../sdk/README.md) — `mod-sdk.zip` の展開と付属サンプルの実行手順

## 配布物

外側のアーカイブを展開して `sha256sum --check SHA256SUMS` を実行します。`mod-sdk.zip` を展開し、同じビルドの `cores3-host.zip` を展開先に置いてください。初期設定・ホスト更新・付属サンプルの試行は [SDK の手順](../../sdk/README.md) を参照してください。任意の `.cpp` ファイルから自作 MOD をビルド・実装する場合（`python3 ports/esp_idf/tools/mod.py build path/to/my_mod.cpp -o my_mod.scmod`）は、[C++ MOD 実装ガイド](./docs/mod/implementation-guide_ja.md) と [C++ MOD API リファレンス](./docs/mod/api_ja.md) を参照してください。

## ビルドと確認

Linux の ESP-IDF 6.1 環境で Git、Node.js 22、C++20 対応の g++ を用意し、リポジトリのルートから実行します。

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tests/host_components.py build
python tests/avatar3d.py
```

初回は固定したリビジョンの依存を取得し、wasm3 にパッチを適用します。LovyanHAL は上流のリビジョンをそのまま使用します。最後の2コマンドはリンク対象の検査とPCでの描画・入力試験です。実機は不要です。

出力は `build/stack-chan-host.bin` です。専用の[パーティション構成](./partitions.csv)と音声辞書を使います。Moddable 版の更新用バイナリとしては使用できません。
