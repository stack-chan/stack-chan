# 実機テストの手順（CoreS3 C++ ホスト）

> **非対応の案内:** Moddable 版の `npm run test:hardware`（JSON プランで `.xsa` を `xs` パーティションへ書き込むテストランナー）は **C++ 版では利用できません**。CoreS3 C++ ホストでは、[firmware.py](../../tools/firmware.py) と [mod.py](../../tools/mod.py) による `.scmod` の A/B スロット書き込み（`mod_a` / `mod_b`）、各サンプル MOD での目視・聴取確認、および必要に応じた Kconfig のシリアル診断機能を組み合わせて検証します。

詳細なオプションや Kconfig コマンド仕様は [hardware-test.md](hardware-test.md) も参照してください。

## 事前準備と安全上の注意

- **書き込み環境**: 実機のシリアルポート（Linux は `/dev/ttyACM0`、Windows は `COM6` など）を開ける OS に、ESP-IDF 6.1 の Python 環境（`esptool` と `pyserial`）を用意します。
- **MOD ビルド環境**: Python 3.10 以降と wasm32 対応の `clang++` / `wasm-ld` を用意します（[SDK の手順](../../../../sdk/README.md)）。
- **可動範囲の確保**: サーボを動かす MOD（`default_behavior`、`m5stackchan_smoke`、`calibration`、`pose_sync`、`setup_rs30x`、`dynamixel`）を試す前に、首の周囲に障害物がないことを確認します。
- **記録の保管**: ビルド済み `.scmod` やテスト記録は `firmware/ports/esp_idf/build/` の外（例: `$HOME/stackchan-hardware/`）へ保存し、Wi-Fi パスワードや API キーなどの秘密情報はメモに残さないでください。
- **排他実行**: 同じ機体に対して複数の書き込みやシリアル接続を同時に行わないでください。`mod.py install` の実行中に SD カードから MOD を切り替えないでください。

## ホストと試験用 MOD の準備

ホスト ZIP の作成・入手方法は [ビルドと書き込み](../setup/flashing-firmware_ja.md) および [ホストの説明](../../README_ja.md) を参照してください。リポジトリのソースから進めるか、GitHub Actions の配布版アーカイブ（`stack-chan-cores3-cpp`）を使うかに応じて、下の**どちらか一方の経路**を選んで実行します。

### リポジトリのソースから実行する場合（ローカル生成）

リポジトリルートから `firmware/` へ移動します（`firmware.py package` で `-o` に別パスを指定した場合は読み替えてください）。

```sh
cd firmware
```

ホスト導入は、空・消去済み機体の初回導入（`setup`）か、同じ `partitions.csv` の既存 C++ ホストの更新（`update`）の**どちらか一方のみ**実行します。

- 初回導入（ブートローダ、パーティション、ホスト、音声辞書、初期 MOD）:
  ```sh
  python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
  ```
- 既存 C++ ホストのホスト本体のみ更新:
  ```sh
  python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT
  ```

引き続き `firmware/` から、`$HOME/stackchan-hardware/` 配下に新規作業ディレクトリを作成し、サブシェル内の `set -e` で試験用 `.scmod` をビルドします（既存ファイルの削除や再利用を防ぎ、失敗時は現在のシェルを終了せずに停止します）。エラーが出た場合は次の `mod.py install` 手順へ進まず原因を解消してください。

```sh
unset OUT_DIR
mkdir -p "$HOME/stackchan-hardware" && OUT_DIR="$(mktemp -d "$HOME/stackchan-hardware/run.XXXXXX")" && (
  set -e
  python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o "$OUT_DIR/default.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$OUT_DIR/smoke.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$OUT_DIR/minigames.scmod"
  printf 'Prepared MODs in %s\n' "$OUT_DIR"
)
```

### 配布版アーカイブから実行する場合（`mod-sdk.zip` 展開先 + `cores3-host.zip`）

`stack-chan-cores3-cpp` 内の `mod-sdk.zip` を展開し、その展開先ルートに `cores3-host.zip` を配置します。以下のコマンドは**展開先ルートでそのまま実行します（`cd firmware` は不要）**。

ホスト導入は `setup` または `update` の**どちらか一方のみ**実行します。

- 初回導入（空・消去済み機体）:
  ```sh
  python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
  ```
- 既存 C++ ホストのホスト本体のみ更新:
  ```sh
  python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT
  ```

`mod-sdk.zip` には `packages/examples/` のみが収録され `packages/default_behavior/` は含まれないため、`$HOME/stackchan-hardware/` 配下に新規作業ディレクトリを作成し（既存ファイルは削除も再利用もしません）、サブシェル内の `set -e` で `cores3-host.zip` から `default-behavior.scmod` を展開し、サンプル MOD をビルドしたうえで `default.scmod` へ改名します。`unzip` 未導入を含む展開・ビルド失敗時は現在のシェルを終了せず即座に停止し、`$OUT_DIR/default.scmod` も作成されません。異常終了した場合は次の `mod.py install` 手順へ進まず原因を解消してください。

```sh
unset OUT_DIR
mkdir -p "$HOME/stackchan-hardware" && OUT_DIR="$(mktemp -d "$HOME/stackchan-hardware/run.XXXXXX")" && (
  set -e
  unzip -j cores3-host.zip default-behavior.scmod -d "$OUT_DIR"
  python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$OUT_DIR/smoke.scmod"
  python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$OUT_DIR/minigames.scmod"
  mv "$OUT_DIR/default-behavior.scmod" "$OUT_DIR/default.scmod"
  printf 'Prepared MODs in %s\n' "$OUT_DIR"
)
```

## 実機での確認手順

上記の準備ブロックが正常終了したことを確認したうえで、引き続き `firmware/`（配布版の展開 SDK を使う場合は展開先ルート）から `$OUT_DIR`（末尾に表示された出力先ディレクトリ。別シェルへ移った場合は該当パスを指定）内の `.scmod` を 1 つずつ書き込み、`Booted mod_a, generation ...`（または `mod_b`）の表示と実機動作を確認します。

```sh
python3 ports/esp_idf/tools/mod.py install "$OUT_DIR/default.scmod" --port PORT
```

書き込み成功と `mod-boot: ready` はフラッシュ照合と起動完了を示すだけで、音・表示・タッチ・サーボの合格とは別です。実際に観察できた結果のみを記録し、確認できない項目は理由付きでスキップ扱いにしてください。

- **初期 MOD（`default.scmod`）**: 起動画面と設定（Wi-Fi / 音量 / 言語 / タイムゾーン）、Drawer の「音を再生」「録音と再生」「Speak」「カメラ」「サーボ」「LED」「顔 / 表情 / 手 / 配色」を確認します。
- **首・頭部 LED スモーク（`smoke.scmod`）**: Drawer の「首・LEDの動作確認」で PY32 電源・微小ヨー/ピッチ動作・赤点灯 / 緑点滅 / レインボー / 消灯を確認します（[m5stackchan-cores3-smoke.md](m5stackchan-cores3-smoke.md)）。
- **タッチ・ミニアプリ（`minigames.scmod`）**: ミニアプリ一覧から Jump / Catch を起動し、タップ応答と描画を確認します。
- **USB Audio Dock / SD カード**: 必要に応じて `dock_bridge.scmod`（[android-usb-audio.md](android-usb-audio.md)）や SD カードからの `.scmod` 切替（[sd-files.md](sd-files.md)）、外付けユニット系サンプル（[SDK のサンプル一覧](../../../../sdk/README.md)）を確認します。

## スクリプト補助・診断ビルド（任意の Kconfig）

タッチ操作や描画結果・サーボ通信をシリアル経由で半自動検証したい場合は、[Kconfig.projbuild](../../main/Kconfig.projbuild) の診断オプションを有効にしてホストをビルドします。

- `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`: USB Serial/JTAG から 1 行コマンドを受け付けます（[touch_console.hpp](../../main/touch_console.hpp)）。
  - `tap <x> <y>` / `down` / `move` / `up`: 画面座標（`0..319`, `0..239`）の仮想タッチを投入します。
  - `watch <x> <y>`: 指定座標の RGB565 出力変化を `ui-pixel` として記録します。
  - `proof 0 0` / `panel 0 0`: 画面 CRC やヒープ残量（`ui-proof`、`ui-panel`、`ui-heap`、`usb-*`）を出力します。
  - `bench <0..5> 0` / `scrl <0..2> 0`: 描画・スクロール計測を行います（[rendering-performance.md](rendering-performance.md)）。
  - 画面遷移（`ui-lcd`）や再生統計（`ui-audio`）のログも有効になります。
- `CONFIG_STACKCHAN_TEST_NECK_TRACE=y`: PY32 電源、サーボ `ping`、トルク、目標角書き込みと位置読み出しを `neck-hil` として記録します。
- `CONFIG_STACKCHAN_TEST_INPUT_CAPTURE=y`: Si12T タッチパネルと BMI270 加速度の生サンプルを `physical-input` として記録します。

通常配布用ビルドではこれらを無効のままにします。なお USB Audio Dock 稼働中は USB Serial/JTAG を占有するため、診断コンソール入力と通常ログは一時停止します。

## 中断時の復旧と PC 側テスト

- **書き込み中断**: `mod.py install` は非アクティブ側の `mod_a`/`mod_b` だけを書き換えるため、Ctrl+C 等で中断しても稼働中スロットは壊れません。本体を再起動してシリアルで起動状態を確認したうえで再実行してください。
- **両スロット無効時**: 画面に `USB recovery: install a MOD` の吹き出しが表示され、シリアルへ `mod-boot: recovery` が出力されます。正常な `.scmod` を `mod.py install` で書き込めば復旧できます。
- **ポートロック**: `firmware.py` と `mod.py` は一時ディレクトリにポート別の OS ロック（`stackchan-port-*.lock`）を取ります。エラーが出た場合は、別の `esptool` やシリアルモニタがポートを掴んでいないか確認してください。
- **実機不要の事前確認**（フルチェックアウト + ESP-IDF 6.1 + `clang++`/`wasm-ld`、`avatar3d.py` には C++20 対応 `g++` が必要）: ホストのビルドと境界・描画テスト（`build/project_description.json` の検証と `prepare.py` で取得した ShapoGFX による 3D アバター検証）を実行したあと、`mod-sdk.zip` の出力、ローカルでの初期 MOD ビルド、必須引数 `--default-mod` と `-o` を指定した `cores3-host.zip` の生成で両 ZIP を `build/dist` に揃え、`standalone.py` を実行します。このブロックは必ずフルチェックアウトのリポジトリルートからサブシェル内の `set -e` で実行し、ビルド失敗時に古い `build/default.scmod` から `package` や検査へ進まないようにします（現在のシェルは終了しません）。（ローカルビルドせず展開済みの `stack-chan-cores3-cpp` アーティファクトを `standalone.py` に渡す場合は、生成元と同一リビジョンのフルチェックアウトが必要です。）

  ```sh
  (
    set -e
    cd firmware/ports/esp_idf
    python prepare.py
    idf.py build
    python tests/host_components.py build
    python tests/avatar3d.py
    python tools/mod.py export-sdk -o build/dist/mod-sdk.zip
    python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/default.scmod
    python tools/firmware.py package --default-mod build/default.scmod -o build/dist/cores3-host.zip
    python ../../sdk/tests/standalone.py build/dist
  )
  ```
