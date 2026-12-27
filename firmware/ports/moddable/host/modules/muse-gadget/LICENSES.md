# Muse Gadget SDK と cJSON

M5StopWatch の Host を初めてビルドするときに Git とネットワーク接続が必要です。
`firmware/` で `npm run build:m5stack_stopwatch` を実行すると、通常ビルドと配布用ビルドで同じ依存を使います。
MOD 単体のビルドには SDK の取得は不要です。

## Muse Gadget SDK

Copyright (c) Meta Platforms, Inc. and affiliates. [Apache License 2.0](../../../../../../LICENSE)

[上流リポジトリ](https://github.com/facebookincubator/muse-gadget-sdk) のコミットを
[prepareMuseSdk](../../../scripts/lib/idf-dependencies.mjs) で固定しています。
Git で取得したソースは `dist/dependencies/muse-gadget-sdk/` に置きます。
ビルド対象は `esp32/components/noise_core` と `esp32/main` のペアリング関連ファイルです。

[ローカルパッチ](../../../patches/muse-pairing-diagnostics.patch) は復号の失敗理由、カウンターと暗号の自己テスト、
これらの検証とホスト側の暗号ライブラリ名への対応を追加します。
SDK のコミットまたはパッチが変わると、新しいディレクトリに取得します。
キャッシュを作り直す場合は `npm run clean` でビルド出力全体を消去してから再ビルドします。

## cJSON

[Host manifest](host.manifest.json) で指定する `espressif/cjson` を ESP-IDF Component Manager が取得します。

Copyright (c) 2009-2017 Dave Gamble and cJSON contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
