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

ホスト ZIP の作成・入手方法は [ビルドと書き込み](../setup/flashing-firmware_ja.md) および [ホストの説明](../../README_ja.md) を参照してください。指定する ZIP パスは入手方法によって異なります。

- **リポジトリでローカル生成した場合**（`firmware/ports/esp_idf` で `firmware.py package` を実行）: `firmware/` 起点では `ports/esp_idf/build/dist/cores3-host.zip`（または `-o` で指定した出力先）。
- **GitHub Actions の配布版を使う場合**（`stack-chan-cores3-cpp` 内の `cores3-host.zip` を `firmware/` または `mod-sdk.zip` 展開先へ配置）: `cores3-host.zip`。なお `mod-sdk.zip` には `packages/examples/` のみが収録され `packages/default_behavior/` は含まれないため、配布版で初期 MOD を導入・再投入する場合は `cores3-host.zip` 内の `default-behavior.scmod` を取り出して使います。

リポジトリルートから `firmware/` へ移動し、ホスト導入（初回は `setup`、既存 C++ ホストの更新は `update`）と試験用 `.scmod` のビルドを行います（カレントディレクトリに置いた配布版を使う場合は `ports/esp_idf/build/dist/cores3-host.zip` を `cores3-host.zip` に置き換えてください）。

```sh
cd firmware
# 初回導入（ブートローダ、パーティション、ホスト、音声辞書、初期 MOD）
python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT

# 同じパーティション構成の C++ ホストのみ更新
python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT

# 試験用 MOD をビルド（出力先はリポジトリ外を推奨）
python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o "$HOME/stackchan-hardware/default.scmod"
python3 ports/esp_idf/tools/mod.py build packages/examples/m5stackchan_smoke/mod.cpp --std c++20 -o "$HOME/stackchan-hardware/smoke.scmod"
python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o "$HOME/stackchan-hardware/minigames.scmod"
```

## 実機での確認手順

引き続き `firmware/` から `.scmod` を 1 つずつ書き込み、`Booted mod_a, generation ...`（または `mod_b`）の表示と実機動作を確認します。

```sh
python3 ports/esp_idf/tools/mod.py install "$HOME/stackchan-hardware/default.scmod" --port PORT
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
- **実機不要の事前確認**: `firmware/ports/esp_idf` で先に `python prepare.py` と `idf.py build` を実行したうえで、`python tests/host_components.py build`（`build/project_description.json` を検証）と `python tests/avatar3d.py`（`prepare.py` で取得した ShapoGFX と C++20 対応 `g++` が必要）を実行できます。配布検証の `python ../../sdk/tests/standalone.py build/dist` を実行する場合は、あらかじめ `build/dist/mod-sdk.zip`（`python tools/mod.py export-sdk -o build/dist/mod-sdk.zip`）と `build/dist/cores3-host.zip`（`firmware.py package`）を作成しておく必要があります。
