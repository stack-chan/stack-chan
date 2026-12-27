# CoreS3 向け C++ ホスト（試験版）

CoreS3 の LCD、タッチ、音声と通信を扱い、ShapoGFX で顔と手を描画します。既存の[Moddable版](../moddable/README_ja.md)の配布経路は変わりません。GitHub Actions の「CoreS3 C++ host」で `stack-chan-cores3-cpp` をダウンロードできます。

## 配布物

外側のアーカイブを展開して `sha256sum --check SHA256SUMS` を実行します。`mod-sdk.zip` を展開し、同じビルドの `cores3-host.zip` を展開先に置いてください。[SDKの手順](../../sdk/README.md)で、サンプルのビルド、初期設定、ホスト更新、MODの入れ替えを試せます。

## ビルドと確認

Linux の ESP-IDF 6.1 環境で Git、Node.js 22、C++20 対応の g++ を用意し、リポジトリのルートから実行します。

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tests/host_components.py build
python tests/avatar3d.py
```

初回は固定したリビジョンの依存を取得し、LovyanHAL と wasm3 にパッチを適用します。最後の2コマンドはリンク対象の検査とPCでの描画・入力試験です。実機は不要です。

出力は `build/stack-chan-host.bin` です。専用の[パーティション構成](partitions.csv)と音声辞書を使います。Moddable 版の更新用バイナリとしては使用できません。
