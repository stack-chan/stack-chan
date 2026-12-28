# ビルドと書き込み

[English](./flashing-firmware.md)

この文書では、CoreS3 C++ ホストのビルド時設定、ホストと WebAssembly MOD (`.scmod`) のビルド・書き込み手順、ログ確認、C++ 版内での初期 MOD 復帰、および Moddable（JavaScript）版・工場出荷版からの移行手順を説明します。

## ホスト・MOD・パーティション構成

C++ 版ファームウェアは、ESP-IDF 6.1 上で動作するネイティブ C++ の**ホスト** (`stack-chan-host.bin`) と、サンドボックス化された `wasm3` インタプリター上で動作する **WebAssembly MOD** (`.scmod`、MOD ABI v1) に分かれています。

フラッシュには専用の 16 MB パーティション構成（[`partitions.csv`](../../partitions.csv)）を使用します。

| パーティション | Type / SubType | Offset | サイズ | 用途 |
| --- | --- | --- | --- | --- |
| `nvs` | `data` / `nvs` | `0x9000` | 16 KB | 本体設定、Wi-Fi 認証情報、サーボ設定 |
| `phy_init` | `data` / `phy` | `0xf000` | 4 KB | 無線キャリブレーション領域 |
| `factory` | `app` / `factory` | `0x10000` | 4 MB | C++ ホスト本体 (`stack-chan-host.bin`) |
| `mod_a` | `data` / `0x40` | 自動配置 | 512 KB | MOD スロット A (`SCM1` ヘッダー + CRC32 + 世代番号 + `.wasm`) |
| `mod_b` | `data` / `0x41` | 自動配置 | 512 KB | MOD スロット B（A/B 切替と自動フォールバック） |
| `voice_dict` | `data` / `0x42` | 自動配置 | 2 MB | 内蔵日本語音声辞書 (`stackchan-ja.aqd`) |

> [!WARNING]
> このパーティション構成は Moddable（JavaScript）版や M5Stack 工場出荷版と互換性がありません。**Wi-Fi・言語・サーボ校正値などの設定や MOD は、Moddable（JavaScript）版と C++ 版の間で自動移行（引き継ぎ）されません**（双方向とも非対応）。Moddable 版の機体へ直接 `update` することはできず、[`tools/firmware.py`](../../tools/firmware.py) はパーティション構成が一致しない場合に書き込みを中止します。

## ビルド時のホスト設定

Moddable 版の `manifest_local.json` の代わりに、C++ 版では ESP-IDF の Kconfig（[`main/Kconfig.projbuild`](../../main/Kconfig.projbuild)）、`sdkconfig.defaults`、および [`CMakeLists.txt`](../../CMakeLists.txt) の CMake オプションでホスト設定を行います。既定では [`sdkconfig.defaults`](../../sdkconfig.defaults)、[`sdkconfig.beacon.defaults`](../../sdkconfig.beacon.defaults)（NimBLE BLE 有効化）、および WebRTC 有効時の `components/live_peer/sdkconfig.defaults` が読み込まれます。

`firmware/ports/esp_idf` で `idf.py menuconfig` を実行して変更したあと、ホストを再ビルド・再書き込みしてください。

### サーボドライバーの選択 (`CONFIG_STACKCHAN_SERVO_DRIVER`)

既定値は `"board"` です。起動時に `Board::begin()` が CoreS3 上の PY32 エキスパンダーの有無を確認し、**M5Base**（M5StackChan CoreS3）と **TakaoBase** / 単体 CoreS3 を判別します。

- **`board`（既定）**: M5Base では `m5stackchan` ドライバーに固定されます（PY32 サーボ電源制御、UART1 TX GPIO6 / RX GPIO7、メーカー推奨のチルト 5–85°・パン ±128° 可動域）。M5Base 以外ではサーボを無効（`none`）にします。
- **`preferences`**: 起動時に NVS の `driver.type` 文字列を読み込みます（未設定ならボード既定値）。この値にした場合のみ BLE 設定からの `driver.type` 変更が許可されます。
- **明示指定**: `m5stackchan`、`scservo`、`rs30x`、`dynamixel`、`pwm`、`none`。外部 UART ドライバーの既定ピンは M5Base が UART1 TX6/RX7、TakaoBase が TX2/RX1、PWM はパン GPIO5 / チルト GPIO2 です。配線・ID・オフセット・通信速度は NVS の `driver` 名前空間（`port`、`transmit`、`receive`、`panId`、`tiltId`、`pwmPan`、`pwmTilt`、`offsetPan`、`offsetTilt`、`baudrate`、`timeoutMs`）で変更できます。

詳細は [`components/robot_io/external-servos.md`](../../components/robot_io/external-servos.md) を参照してください。外部サーボの配線・実角度・電流は C++ 版では実機未確認です。

### インターネットに接続しないネットワークでの時刻同期 (`CONFIG_STACKCHAN_BOOT_SNTP_SERVER`)

初期 MOD (`default_behavior`) の起動時 Wi-Fi 接続では、TLS 通信に備えて SNTP でシステム時刻を同期します（時刻がすでに設定済みの場合は省略されます）。

- 既定値: `"pool.ntp.org"`
- **LAN 内 NTP サーバーを使う場合**: `idf.py menuconfig` の **Stack-chan Wi-Fi** 配下にある `CONFIG_STACKCHAN_BOOT_SNTP_SERVER` に到達可能なホスト名または IP アドレスを設定し、UDP ポート 123 を許可してください。
- **時刻同期を行わない場合**: `CONFIG_STACKCHAN_BOOT_SNTP_SERVER` を空文字（`""`）にすると、IP アドレス取得のみで起動を完了します。

同期に失敗した場合、起動リカバリー画面に設定済みのサーバー名とともに「再試行」「オフライン」の画面ボタンが表示されます。この設定の変更後はホストの再ビルドと書き込みが必要です。

### フォールバック用 Wi-Fi 認証情報 (`CONFIG_STACKCHAN_WIFI_SSID` / `CONFIG_STACKCHAN_WIFI_PASSWORD`)

NVS（`stackchan_cfg` / `wifi`）に Wi-Fi 情報が保存されておらず、オフライン起動も選択されていない場合のみ使われます。パスワードがファームウェアバイナリに埋め込まれるため、ローカル設定をコミットしないでください。通常は本体画面から Wi-Fi を設定することを推奨します（[本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)）。

### CMake の機能切り替えオプション

- `-DSTACKCHAN_ENABLE_WEBRTC=OFF`: WebRTC (`live_peer`) コンポーネントと関連 `sdkconfig.defaults` を除外します。
- `-DSTACKCHAN_ENABLE_WAKENET=OFF`: `stackchan_wakenet` を除外します（ビルド時の Node.js 要件も外れます）。

## ホストの書き込み

以下のコマンドの `PORT` は、接続先のシリアルポート（Linux: `/dev/ttyACM0`、macOS: `/dev/cu.usbmodem*`、Windows: `COMx` など）に置き換えてください。書き込み前にシリアルモニターは閉じてください。

### 方法 A: `tools/firmware.py` と `cores3-host.zip` を使う（推奨）

`firmware.py` は ZIP 内の SHA-256 チェックサム検証、パーティション整合性チェック、必要なフラッシュ領域の書き込み、および `verify-flash` による検証を自動で行います。`cores3-host.zip` は展開せず ZIP のまま渡してください。

#### 1. `cores3-host.zip` を用意する

GitHub Actions の `stack-chan-cores3-cpp` から `cores3-host.zip` を取得するか、`firmware/ports/esp_idf` でビルドしてパッケージを作成します。

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tools/mod.py build ../../packages/default_behavior/mod.cpp -o build/default.scmod
python tools/firmware.py package --default-mod build/default.scmod -o build/dist/cores3-host.zip
```

ローカルで作成した ZIP は `firmware/ports/esp_idf/build/dist/cores3-host.zip` に出力されます。以降の `firmware.py` / `mod.py` コマンドは `firmware/` 直下からの実行を想定し、ローカル生成 ZIP のパス（`ports/esp_idf/build/dist/cores3-host.zip`）で記載しています。GitHub Actions から取得した `cores3-host.zip` を `firmware/`（または `mod-sdk.zip` の展開先）へ配置した場合は、`cores3-host.zip`（または実際のパス）に置き換えて実行してください。

#### 2. 空の機体・消去済み機体の初期設定 (`setup`)

`firmware/` へ移動し（手順 1 の直後は `cd ../..`、`mod-sdk.zip` の展開先から実行する場合は `cores3-host.zip` を指定）、次を実行します。

```sh
python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
```

`setup` はブートローダー、パーティションテーブル、`stack-chan-host.bin`、`default-behavior.scmod`（`mod_a` へ世代 `1` として書き込み）、および `stackchan-ja.aqd`（`voice_dict`）を書き込み、検証後に再起動します。

エラーで停止した場合は、メッセージ内容に応じて次のように対処してください。

- **`MOD slots already provisioned; use update or mod.py install`**: すでに C++ ホストが導入済みの機体です。**フラッシュを消去しないでください。** ホスト更新は下の `firmware.py update`、MOD 入れ替えや初期 MOD 復帰は [C++ 版内で初期 MOD に戻す（フラッシュ消去不要）](#c-版内で初期-mod-に戻すフラッシュ消去不要) または `tools/mod.py install` を使います。
- **`existing voice dictionary differs from the release; setup will preserve it`**: 既存データを保護するため停止しました。**フラッシュを消去しないでください。** 機体の状態を確認し、既存の C++ ホストを更新したい場合は `firmware.py update` を使います。
- **`unexpected mod_a partition`**（その他の `unexpected <name> partition`、`invalid partition table`、`unexpected partition entry`、`device and release partition layouts differ`、`unknown data at 0x...` を含む）: Moddable（JavaScript）版や工場出荷版など別のファームウェア構成が入っている可能性があります。**フラッシュを消去せず**、まず搭載中のファームウェアと元の環境への復旧方法を確認してください。意図して移行する場合のみ [Moddable（JavaScript）版・工場出荷版からの移行（フラッシュ全消去が必要）](#moddablejavascript版工場出荷版からの移行フラッシュ全消去が必要) へ進んでください。
- 成功時の出力: `Initial setup completed.`

#### 3. 既存 C++ ホストの更新 (`update`)

すでに同じパーティション構成の C++ ホストが入っている機体は、`firmware/` から `update` で更新します（`firmware/` または `mod-sdk.zip` の展開先に置いた配布 ZIP を使う場合は `cores3-host.zip` を指定してください）。

```sh
python3 ports/esp_idf/tools/firmware.py update ports/esp_idf/build/dist/cores3-host.zip --port PORT
```

`update` は `factory` パーティションの `stack-chan-host.bin` だけを書き換え、**C++ ホストの** NVS 設定、`voice_dict`、MOD スロットを保持します。Moddable（JavaScript）版や工場出荷版からの移行には使えません。`unexpected mod_a partition`、`invalid partition table`、`device and release partition layouts differ` などのエラーで停止した場合は**フラッシュを消去せず**、搭載中のファームウェアと復旧方法を確認してから移行の要否を判断してください。

- 成功時の出力: `Updated host application.`

### 方法 B: 開発時に `idf.py flash` で直接書き込む

> [!WARNING]
> **全消去済み、または同じ C++ パーティション構成（[`partitions.csv`](../../partitions.csv)）であることを確認済みの開発機だけ**に使用してください。
> [`tools/firmware.py`](../../tools/firmware.py) と異なり、`idf.py flash` は事前のパーティション互換性検査を行いません。[`CMakeLists.txt`](../../CMakeLists.txt) で `esptool_py_flash_to_partition` が設定されているため、ブートローダー、パーティションテーブル、`stack-chan-host.bin`、`voice_dict` (`stackchan-ja.aqd`) を検査なしでそのまま上書きします。Moddable（JavaScript）版や工場出荷版の機体、または構成が未確認の機体では `idf.py flash` を実行せず、[方法 A](#方法-a-toolsfirmwarepy-と-cores3-hostzip-を使う推奨) または [Moddable（JavaScript）版・工場出荷版からの移行（フラッシュ全消去が必要）](#moddablejavascript版工場出荷版からの移行フラッシュ全消去が必要) を使用してください。

条件を確認した開発機では、`firmware/ports/esp_idf` から直接書き込めます。

```sh
idf.py -p PORT flash
```

> [!IMPORTANT]
> `idf.py flash` は `mod_a` / `mod_b` へ MOD を書き込みません。全消去直後の機体では `USB recovery: install a MOD` と表示されるため、続けて `tools/mod.py install` で `default_behavior` などの `.scmod` を導入してください。

### 起動の確認

1. シリアルモニター（`idf.py -p PORT monitor`）または本体画面を確認します。
2. ログに次が出力されることを確認します。
   - `board: base=M5Base ...`（M5Base 以外では `base=TakaoBase ...`）
   - `mod-boot: ready slot=mod_a generation=1`（空の機体・消去済み機体で `firmware.py setup` を実行した直後の例。`update` 後や MOD 入れ替え後は、現在有効な `mod_a` / `mod_b` とその世代番号が出力されます）
3. 画面に `Stack-chan[・＿・]` のスプラッシュ画面が約 3 秒間表示され（「MOD」「設定」ボタン付き）、Wi-Fi 接続（設定時）を経て顔が表示されます。
4. [`default_behavior`](../../../../packages/default_behavior/mod.cpp) 起動時の主な操作:
   - 顔をタップして上部バーを出し、右上のメニューボタンから Drawer を開きます。サーボ動作や音声再生を伴わない安全な動作確認には、**表情**・**吹き出し**・**配色**などの画面項目を試してください（このほか **顔**・**手**・**見回す**・**サーボ**・**Speak**・**音を再生**・**録音と再生**、および対応ハードウェアでは **カメラ**・**LED** も利用できます）。
   - 物理電源ボタンを押すと SD カードからの MOD 管理画面を開きます。

## MOD のビルドと書き込み

### 1. `.scmod` パッケージをビルドする

`firmware/`（または `mod-sdk.zip` の展開先）から実行します。既定は C++17 です。`SceneBuilder` など C++20 を使う MOD（`hello_balloon` 以外のサンプル）は `--std c++20` を指定します。

```sh
# C++17 サンプル
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod

# C++20 サンプル
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
```

`clang++` や `wasm-ld` が自動検出されない場合は、`--compiler` や `--linker` でパスを指定してください。

### 2. USB 経由で書き込む (`tools/mod.py install`)

```sh
python3 ports/esp_idf/tools/mod.py install hello.scmod --port PORT
```

`install` の動作は次のとおりです。

1. `mod_a` / `mod_b` のヘッダーを読み取り、再起動ログの `mod-boot: ready slot=... generation=...` から現在動作中のスロットを確認します。
2. ROM ブートローダーで停止したままスロット変化がないことを再確認し、**非アクティブ側のスロット**へ `generation = 最大世代 + 1` で書き込み、`verify-flash` で検証します。
3. 再起動し、書き込んだスロットと世代で `mod-boot: ready` が返ることを確認します。

成功時の出力例:

```text
Booted mod_b, generation 2.
```

> [!NOTE]
> MOD を入れ替えても C++ 版の NVS 設定は保持されますが、動作中の MOD が切り替わるため、先に `default_behavior` で Wi-Fi などの接続設定を済ませてください。また、USB 書き込みと並行して SD カードから MOD を切り替えないでください。スロット変更を検出して停止した場合は、本体を再起動してからやり直してください。

### 3. 代替手段: SD カードからインストールする

FAT 形式の microSD カードの `/mods/` ディレクトリに `.scmod` ファイルを配置します（ファイル名は半角英数字・`-`・`_` のみ、末尾 `.scmod`、最大 70 文字）。`default_behavior` の起動画面の「MOD」ボタンまたは電源ボタンから一覧を開いてインストールできます。SD カードの運用制約は [CoreS3 SD ファイルと GPIO35 共有ガード](../host/sd-files.md) を参照してください。

### 自動ロールバックと USB リカバリー

- 新しく入れた MOD が `SC_LAUNCH` または `SC_CONTEXT_CREATED` で失敗・トラップした場合、ホストは `mod-boot: reject slot=...` を記録し、もう一方の有効なスロットへ自動でフォールバックします。
- 両スロットとも起動できない場合は `mod-boot: recovery A=... B=...` を出力し、画面に `USB recovery: install a MOD` と表示します。この状態から `tools/mod.py install` で有効な `.scmod` を書き込んで復旧できます。

## デバッグとログ確認

Moddable 版の `xsbug` / `xsdb` は使用できません。CoreS3 内蔵の USB Serial/JTAG コンソール（`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`）を `idf.py monitor` で確認します。

```sh
cd firmware/ports/esp_idf
idf.py -p PORT monitor
```

終了は `Ctrl+]` です。

- **USB ポートの競合**: `firmware.py`、`mod.py`、または USB Audio Dock（`dock_bridge`）を使う間は `idf.py monitor` を閉じてください。
- **診断用 Kconfig オプション**（`main/Kconfig.projbuild`）:
  - `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE`: USB シリアル経由の座標入力（`tap` / `down` / `move` / `up` / `watch`）を有効にします。
  - `CONFIG_STACKCHAN_TEST_NECK_TRACE`: サーボ電源・トルク・目標位置書込・現在位置読取をログ出力します。
  - `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER`: 音声再生中の LCD フレーム描画間隔を計測します。
- **実機不要の検証**: ホスト変更時は `python tests/host_components.py build` と `python tests/avatar3d.py` を実行してください。

## C++ 版内で初期 MOD に戻す（フラッシュ消去不要）

この手順は**すでに CoreS3 C++ ホストが動作している機体のみ**が対象です。フラッシュを消去せず、C++ 版の Wi-Fi や NVS 設定を維持したまま初期 MOD (`default_behavior`) に戻せます（Moddable / JavaScript 版から設定を引き継ぐ手段ではありません）。

- **`cores3-host.zip` から戻す場合（ソースビルド不要）**: `firmware/` から、ZIP 自体は残したまま `default-behavior.scmod` だけを取り出し、[`tools/mod.py`](../../tools/mod.py) で書き込みます（`firmware/` または `mod-sdk.zip` の展開先に配置した配布 ZIP を使う場合は `ports/esp_idf/build/dist/cores3-host.zip` を `cores3-host.zip` に置き換えてください）。

  ```sh
  unzip -j ports/esp_idf/build/dist/cores3-host.zip default-behavior.scmod
  python3 ports/esp_idf/tools/mod.py install default-behavior.scmod --port PORT
  ```

- **リポジトリのソースからビルドして戻す場合**: `packages/default_behavior/mod.cpp` をビルド（`python3 ports/esp_idf/tools/mod.py build packages/default_behavior/mod.cpp -o default-behavior.scmod`）し、`tools/mod.py install` または SD カードの `/mods/` から導入します。

## Moddable（JavaScript）版・工場出荷版からの移行（フラッシュ全消去が必要）

Moddable（JavaScript）版や M5Stack 工場出荷ファームウェアが入っている機体へ C++ 版を初めて導入する場合のみ、先にフラッシュ全体を消去します。使用済み MOD スロットのエラー解消や C++ 版内での初期 MOD 復帰のために全消去しないでください。

> [!CAUTION]
> `erase-flash` を実行すると、NVS（Wi-Fi 設定、言語、タイムゾーン、サーボ校正）、`voice_dict`、ホスト本体、導入済み MOD を含む全領域が完全に消去されます。
>
> **設定値やサーボ校正値は Moddable（JavaScript）版・工場出荷版と C++ 版の間で自動移行されません。** コマンド実行前に必ず次を確認してください。
>
> 1. 再入力が必要な設定・校正値（Wi-Fi 情報、サーボのオフセット・校正値、API トークンなど）を控える。
> 2. 元の環境へ戻す手順を確認しておく（[Moddable（JavaScript）版や工場出荷ファームウェアへ戻す場合](./flashing-firmware-web_ja.md#moddablejavascript版や工場出荷ファームウェアへ戻す場合フラッシュ全消去が必要)）。
> 3. 書き込む `cores3-host.zip` が作業ディレクトリから参照できるパスに存在することを確認しておく（`firmware/` 直下からローカル生成 ZIP を使う場合は `ports/esp_idf/build/dist/cores3-host.zip`、カレントディレクトリに配布 ZIP を置いた場合は `cores3-host.zip`）。
> 4. **復旧の見通しがない場合、現在の設定を失えない場合、または `cores3-host.zip` が手元に用意できていない場合は、ここで停止して `erase-flash` を実行しないでください。**

1. `firmware/`（または `mod-sdk.zip` の展開先）で、消去前に書き込む ZIP が存在することを確認します（配布 ZIP をカレントディレクトリに置いた場合は `cores3-host.zip` を指定）。

   ```sh
   ls -l ports/esp_idf/build/dist/cores3-host.zip
   ```

2. フラッシュを消去します。

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT erase-flash
   ```

3. 同じ作業ディレクトリから、確認した ZIP パスで初期設定を実行します。

   ```sh
   python3 ports/esp_idf/tools/firmware.py setup ports/esp_idf/build/dist/cores3-host.zip --port PORT
   ```

4. 起動後、Wi-Fi などの設定を本体側で再入力してください（[本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)）。

## 次のステップ

- [Web ブラウザーからの書き込み可否と代替手順](./flashing-firmware-web_ja.md)
- [C++ MOD SDK とサンプル一覧](../../../../sdk/README.md)
- [本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)
- [MOD 実装ガイド](../mod/implementation-guide_ja.md)
- [MOD SDK・ABI 概要](../mod/api_ja.md)
- [実機ハードウェアテスト](../host/hardware-test_ja.md)
