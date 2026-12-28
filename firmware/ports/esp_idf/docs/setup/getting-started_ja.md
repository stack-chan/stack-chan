# 環境構築

[English](./getting-started.md)

CoreS3 向け C++ 版では、**ESP-IDF ホストのビルド環境**と **WebAssembly C++ MOD (`.scmod`) のビルド環境**が分かれています。目的に応じて必要なツールだけを用意してください。

## 対応ハードウェアと対象範囲

- **対応機体**: M5Stack CoreS3 / M5StackChan CoreS3（[`CMakeLists.txt`](../../CMakeLists.txt) で `IDF_TARGET=esp32s3` を必須としています）
- **非対応機体**: M5Stack Basic、M5Stack Core2 はこのポートでは非対応です。これらの機体では [Moddable 版](../../../moddable/README_ja.md)を使用してください。
- **接続ケーブル**: CoreS3 内蔵の USB Serial/JTAG と通信できるデータ通信対応 USB Type-C ケーブル

## 目的に応じたセットアップ経路

| 目的 | 必要なツール | ESP-IDF の要否 |
| --- | --- | --- |
| C++ MOD (`.scmod`) のビルドのみ | Python 3.10 以降、wasm32 対応 `clang++` と同バージョンの `wasm-ld`（Ubuntu では `clang` と `lld`） | 不要 |
| 配布済みホストの書き込み・MOD 入れ替え | `esptool` と `pyserial` が入った Python 環境（ESP-IDF 6.1 の Python 環境など） | Python 環境のみ |
| CoreS3 C++ ホストのソースビルド | Linux、ESP-IDF 6.1 (`>=6.1.0,<6.2.0`)、Git、Node.js 22、C++20 対応 `g++` | 必要 |
| 配布 ZIP (`cores3-host.zip` / `mod-sdk.zip`) の作成 | ホストビルド環境 + `clang` と `lld` | 必要 |

## 経路 1: ホストをビルドせず MOD 開発を始める

ビルド済みのホストに対して C++ MOD を開発・導入するだけの場合、ESP-IDF によるホストビルドは不要です。

1. GitHub Actions の「CoreS3 C++ host」から `stack-chan-cores3-cpp` をダウンロードします（リポジトリを直接クローンして使うこともできます）。
2. チェックサムを確認して `mod-sdk.zip` を展開し、同じビルドの `cores3-host.zip` を展開先に配置します。

   ```sh
   sha256sum --check SHA256SUMS
   unzip mod-sdk.zip -d stack-chan-sdk
   cp cores3-host.zip stack-chan-sdk/
   ```

3. Python 3.10 以降と、`--target=wasm32` に対応した `clang++`・`wasm-ld` をインストールします。

   ```sh
   # Ubuntu / Debian の例
   sudo apt-get update
   sudo apt-get install -y clang lld python3
   ```

   [`tools/mod.py`](../../tools/mod.py) は既定で `clang++` を呼び出します（`em++` が `PATH` にある場合は同梱の `clang++` を自動検出します）。別のパスを使う場合は `--compiler` や `--linker` で明示指定できます。

4. 実機への初期設定・更新・MOD インストールには、`esptool` と `pyserial` が利用可能な Python 環境（ESP-IDF 6.1 の Python 環境など）を用意します。

同梱サンプルの一覧と制約は [C++ MOD SDK の手順](../../../../sdk/README.md)を参照してください。

## 経路 2: CoreS3 C++ ホストをソースからビルドする

ホストのビルドと自動検証は Linux（Ubuntu 24.04）と ESP-IDF 6.1（`espressif/idf:v6.1`）で実施されています。Windows / macOS 上でのネイティブホストビルドは CI の対象外です。

### 方法 A: ESP-IDF 6.1 公式コンテナーを使う（Linux 推奨）

CI（`.github/workflows/cores3-idf.yml`）と同じ `espressif/idf:v6.1` イメージを使えます。

```sh
docker run --rm -it \
  -v "$PWD":/workspace -w /workspace \
  espressif/idf:v6.1 bash
```

コンテナー内で Node.js 22 を導入します（既定で有効な `stackchan_wakenet` コンポーネントのビルドで `package-model.mjs` を実行するため必要です。`-DSTACKCHAN_ENABLE_WAKENET=OFF` を指定する場合は不要です）。MOD ビルドや配布パッケージ作成も行う場合は `clang` と `lld` もインストールします。

> [!NOTE]
> Windows (WSL) や macOS ではコンテナーから USB デバイスへの接続が不安定な場合があります。その場合はコンテナー内でビルド・パッケージングだけを行い、実機への書き込みはホスト OS 側から [`tools/firmware.py`](../../tools/firmware.py) / [`tools/mod.py`](../../tools/mod.py) で実行してください。

### 方法 B: Linux 環境に直接導入する

1. ESP-IDF 6.1（[`main/idf_component.yml`](../../main/idf_component.yml) の要件 `>=6.1.0,<6.2.0`）を導入し、環境変数を読み込みます。

   ```sh
   source "$IDF_PATH/export.sh"
   ```

2. 次のツールが `PATH` から呼び出せることを確認します。
   - `git`
   - `node` v22（`components/stackchan_wakenet/package-model.mjs` の実行に使用）
   - C++20 対応の `g++`（[`tests/avatar3d.py`](../../tests/avatar3d.py) のビルドに使用）
   - `clang++` と `wasm-ld`（`default_behavior` を含む C++ MOD のビルドに必要）

### 固定リビジョンの依存を取得する

初回のビルド前に `firmware/ports/esp_idf` で [`prepare.py`](../../prepare.py) を実行します。

```sh
cd firmware/ports/esp_idf
python prepare.py
```

`prepare.py` は `firmware/ports/esp_idf` 配下に固定リビジョンの依存リポジトリを取得し、必要なパッチを適用します。

- `.webrtc`（`esp-webrtc-solution` の `components/esp_peer` のみ sparse checkout）
- `.shapo-gfx`（[`shapo-gfx.rev`](../../shapo-gfx.rev) で固定。環境変数 `STACKCHAN_SHAPOGFX_SOURCE` で差し替え可能）
- `LovyanHAL`（`components/board/cores3-shared-buses.patch` と `components/board/cores3-spi-settle.patch` を適用）
- `.wasm3`（`components/mod_loader/wasm3-dispatch.patch` を適用）
- `.dr_libs`（`dr_libs`）
- `.expected`（`TartanLlama/expected`）

### リポジトリ更新後の依存同期

`prepare.py`、`shapo-gfx.rev`、またはパッチが更新された場合は、`firmware/ports/esp_idf` で再度 `python prepare.py` を実行してください。新しいリビジョンを取得し、現在のパッチがそのまま適用済みでない場合のみ適用します。以前に適用した旧パッチが新しいリビジョンや更新後のパッチと競合して `prepare.py` が失敗した場合は、必要なローカル変更を保護したうえで、新しいクリーンな作業ツリーで `python prepare.py` をやり直してください（または対象の依存ディレクトリを退避してクリーンに再作成してください）。

## 環境の確認

### 1. ツールバージョンの確認

```sh
idf.py --version
node -v
g++ --version
clang++ --version
wasm-ld --version
```

ESP-IDF が `6.1.x`、Node.js が `v22.x`、`clang++` と `wasm-ld` が同じメジャーバージョンであることを確認します。

### 2. MOD ビルドの確認（ESP-IDF・実機不要）

`firmware/`（または `mod-sdk.zip` の展開先）で実行します。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o /tmp/hello.scmod
```

エラーなく `/tmp/hello.scmod` が生成されれば MOD ビルド環境は正常です。`SceneBuilder` を使う C++20 MOD の確認には `--std c++20` を付けます。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o /tmp/ai.scmod
```

### 3. ホストビルドと PC 検証の確認（実機不要）

ESP-IDF 6.1 の環境を読み込んだ状態で `firmware/ports/esp_idf` から実行します。

```sh
python prepare.py
idf.py build
python tests/host_components.py build
python tests/avatar3d.py
```

確認ポイント:

- `idf.py build` が完了し、`build/stack-chan-host.bin` が生成されること
- `python tests/host_components.py build` が終了コード `0` で完了し、`CoreS3 uses LovyanHAL and local board, speech and servo components` と出力されること
- `python tests/avatar3d.py` が PC 上で RGB565 バンド描画・入力検証を実行し、終了コード `0` で完了すること

## 次のステップ

- [ビルドと書き込み](./flashing-firmware_ja.md)
- [Web ブラウザーからの書き込み可否と代替手順](./flashing-firmware-web_ja.md)
- [本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)
- [CoreS3 C++ 版ドキュメント一覧](../README_ja.md)
