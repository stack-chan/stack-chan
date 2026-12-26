# Sceneタッチ再生 MOD（ESP-IDF / CoreS3）

GitHub の PR #869 を含む `codex/stackchan-core-layout` の
`6370a3c74639598c16a9c2e864aebbe998dff23f` を基準にした確認用 MOD です。
旧 Moddable/XS ホストにはインストールできません。

## 実機で確認する

1. ESP-IDF 版ホストの入った M5StackChan CoreS3 を使います。別の MOD を動かしている場合、
   先に元へ戻すための .scmod を手元に用意しておきます。
2. 手元のリポジトリのルートから、対象ポートを指定して **MOD だけ**をインストールします。
   例の `COM12` は実際のポートに置き換えてください（Linux なら `/dev/ttyACM0` など）。

   ```sh
   python firmware/ports/esp_idf/tools/mod.py install /path/to/scene-tap.scmod --port COM12
   ```

   ESP-IDF ホスト用の MOD インストーラーが、対象機の `mod_a` / `mod_b` の片方を
   更新します。工場イメージ、設定、音声辞書は書き換えません。
3. 顔画面で **Tap the face to play** と出たら、顔をタップして指を離します。

| 順番 | 最大時間 | 見えるもの |
| :-- | :-- | :-- |
| 1 Wink | 1.65秒 | 左右に視線を移し、片目を閉じてハート |
| 2 Clap | 2.05秒 | 拍手、ハート、オレンジの点滅 |
| 3 Idea | 2.95秒 | 本を読んで考え、途中で本をしまってひらめき |
| 4 Guitar | 2.95秒 | ギター、驚きのエフェクト、虹色の LED |

4 の次は 1 に戻ります。再生中のタップはキューに入れず、前の演出を片付けて次へ切り替えます。
自然終了や MOD 終了でも手・小物・エフェクト・LED を片付けます。
LED のない機種では顔の演出だけが進みます。通信、音声再生、サーボ指令は使いません。

## 何を検証しているか

PR #869 の `firmware/core/scene/scene.c` をそのまま MOD に静的リンクしています。
Scene エンジンの補間、キュー発火、LED パターンを評価し、結果を既存の MOD SDK で表示します。
これは公開 Scene ABI を新設する変更ではありません。ホスト側の複数 MOD・機能間の
資源調停や物理サーボの動作は検証対象外です。

PC では、実際のホストと同じ wasm3 の固定リビジョンとディスパッチパッチを使って
ビルド済み MOD を動かし、疑似ホストで4パターンの順送り、描画・LED命令の内容、
途中切り替え、自然終了、終了時の片付け、LED 不在、時刻の逆行、タイマー失敗を確認しました。
実機のタッチ、画面の見え方、LED 発光は未確認です。

## 再ビルド

この PR のブランチをチェックアウトし、リポジトリのルートで実行します。
[WASI SDK 25.0](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-25) の
展開先を指定します。生成物は WASI の実行環境を要求しません。
WASI SDK の libc は MOD 内に必要な関数だけを静的にリンクします。

```sh
python firmware/packages/probes/scene_tap/build.py --wasi-sdk /path/to/wasi-sdk-25.0 -o /tmp/scene-tap.scmod
```

### PC テスト（Linux）

以下はリポジトリのルートで実行します。検証用の一時ディレクトリに wasm3 を取得します。

```sh
set -eu
work="$(mktemp -d)"
esp=firmware/ports/esp_idf
loader="$esp/components/mod_loader"
git clone https://github.com/wasm3/wasm3.git "$work/wasm3"
git -C "$work/wasm3" checkout 28ecb9af6d2040e474a70f7cb7f43666740141fb
git -C "$work/wasm3" apply "$PWD/$loader/wasm3-dispatch.patch"
for file in m3_bind m3_code m3_compile m3_core m3_deterministic m3_env m3_exec m3_function m3_info m3_module m3_parse m3_snapshot m3_validate m3_xxh64; do
  cc -std=gnu99 -O2 -foptimize-sibling-calls -Dd_m3UseDispatchLoop=1 \
    -Dd_m3HasGasMetering=1 -Dd_m3MaxLinearMemoryPages=8 -Dd_m3MaxNativeStack=16384 \
    -c "$work/wasm3/source/$file.c" -o "$work/$file.o"
done
c++ -std=c++17 -O2 -I firmware/abi/include -I "$loader/include" -I "$work/wasm3/source" \
  firmware/packages/probes/scene_tap/wasm3_test.cpp "$loader/mod_loader.cpp" "$work"/*.o -o "$work/test"
"$work/test" /tmp/scene-tap.scmod
```
