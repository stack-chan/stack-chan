# Web ブラウザーからの書き込み可否と代替手順

[English](./flashing-firmware-web.md)

## 対応状況: 非対応

[ｽﾀｯｸﾁｬﾝ Web ファームウェア書き込み](https://stack-chan.github.io/stack-chan/web/flash/)は **CoreS3 向け C++ ホストには対応していません**。

Web インストーラーが配布しているのは Moddable（JavaScript）版のマニフェスト（`M5Stack`、`M5Stack Core2`、`M5Stack CoreS3`、`M5StackChan CoreS3`、`M5StopWatch`）のみです。Moddable 版をブラウザーから書き込む手順は [Moddable 版のガイド](../../../moddable/docs/setup/flashing-firmware-web_ja.md)を参照してください。

> [!WARNING]
> CoreS3 C++ ホストは専用の 16 MB パーティション構成（[`partitions.csv`](../../partitions.csv)：`factory`、`mod_a`、`mod_b`、`voice_dict`）を使用します。**Wi-Fi・言語・サーボ校正値などの設定や MOD は、Moddable（JavaScript）版・工場出荷版と C++ 版の間で自動移行（引き継ぎ）されません**（双方向とも非対応）。Web インストーラーで Moddable 版を書き込むと C++ ホストは上書きされ、逆に Moddable 版の機体へ C++ ホストを直接上書き更新することもできません。

## ソースビルドなしでの代替手順（配布物 + CLI）

ホストをソースからビルドしなくても、GitHub Actions の配布物と [`tools/firmware.py`](../../tools/firmware.py) を使って CoreS3 へ導入・更新できます。

### 前提

- データ通信対応の USB Type-C ケーブルで接続した M5Stack CoreS3 / M5StackChan CoreS3
- `esptool` と `pyserial` が使える Python 3.10 以降の環境（ESP-IDF 6.1 の Python 環境など）
- GitHub Actions の「CoreS3 C++ host」からダウンロードした `stack-chan-cores3-cpp` アーカイブ

### 1. 配布物の検証と展開

`cores3-host.zip` は展開せず ZIP のまま配置します（[`sdk/README.md`](../../../../sdk/README.md) も参照）。

```sh
sha256sum --check SHA256SUMS
unzip mod-sdk.zip -d stack-chan-sdk
cp cores3-host.zip stack-chan-sdk/
cd stack-chan-sdk
```

以降の手順では `PORT` を接続先のポート名（`/dev/ttyACM0`、`/dev/cu.usbmodem*`、`COM3` など）に置き換え、シリアルモニターを閉じてから実行してください。

### 2A. 既存 C++ ホストの更新・C++ 版内での初期 MOD 復帰（フラッシュ消去不要）

**すでに同じパーティション構成の CoreS3 C++ ホストが動作している機体のみ**が対象です。C++ 版の NVS 設定を維持します（Moddable / JavaScript 版から設定を引き継ぐ手段ではありません）。

- **C++ ホストの更新**（`factory` 領域のみ更新し、C++ 版の NVS・音声辞書・MOD スロットを保持）:

  ```sh
  python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT
  ```

  `unexpected mod_a partition`（その他の `unexpected <name> partition`、`invalid partition table`、`unexpected partition entry`、`device and release partition layouts differ` を含む）で停止した場合は**フラッシュを消去せず**、搭載中のファームウェアと復旧方法を確認してから移行の要否を判断してください。

- **C++ 版内で初期 MOD に戻す**（C++ 版の NVS 設定を保持・フラッシュ消去不要）: `cores3-host.zip` 自体は残したまま `default-behavior.scmod` だけを取り出し、[`tools/mod.py`](../../tools/mod.py) で書き込みます。

  ```sh
  unzip -j cores3-host.zip default-behavior.scmod
  python3 ports/esp_idf/tools/mod.py install default-behavior.scmod --port PORT
  ```

### 2B. 空の機体・消去済み CoreS3 の初期設定 (`setup`)

ブートローダー、パーティションテーブル、`stack-chan-host.bin`、`default-behavior.scmod`、`stackchan-ja.aqd` を書き込みます。

```sh
python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
```

- `MOD slots already provisioned; use update or mod.py install` または `existing voice dictionary differs` で停止した場合は**フラッシュを消去せず**、既存 C++ ホスト向けの手順 **2A** を使ってください。
- `unexpected mod_a partition`（その他の `unexpected <name> partition`、`invalid partition table`、`unexpected partition entry`、`device and release partition layouts differ`、`unknown data at 0x...` を含む）で停止した場合は**フラッシュを消去せず**、まず搭載中のファームウェアと元の環境への復旧方法を確認してください。意図して移行する場合のみ **2C** へ進んでください。

### 2C. Moddable（JavaScript）版・工場出荷版からの移行（フラッシュ全消去が必要）

Moddable（JavaScript）版または M5Stack 工場出荷ファームウェアが入っている機体へ C++ 版を初めて導入する場合のみ実行します。

> [!CAUTION]
> `erase-flash` を実行すると、NVS に保存された Wi-Fi 設定・言語・タイムゾーン・サーボ校正や導入済み MOD を含むすべてのデータが完全に消去されます。
>
> **設定値やサーボ校正値は Moddable（JavaScript）版・工場出荷版から C++ 版へ自動移行されません。** コマンド実行前に必ず次を確認してください。
>
> 1. 再入力が必要な設定・校正値（Wi-Fi 情報、サーボのオフセット・校正値、API トークンなど）を控える。
> 2. 元の環境へ戻す手順を確認しておく（[Moddable（JavaScript）版や工場出荷ファームウェアへ戻す場合](#moddablejavascript版や工場出荷ファームウェアへ戻す場合フラッシュ全消去が必要)）。
> 3. 手順 1 で作成した `stack-chan-sdk/` に移動しており、`cores3-host.zip` が存在することを確認しておく。
> 4. **復旧の見通しがない場合、現在の設定を失えない場合、または `cores3-host.zip` が手元に用意できていない場合は、ここで停止して `erase-flash` を実行しないでください。**

1. `stack-chan-sdk/` で、消去前に `cores3-host.zip` が存在することを確認します。

   ```sh
   ls -l cores3-host.zip
   ```

2. フラッシュを消去します。

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT erase-flash
   ```

3. 同じ `stack-chan-sdk/` から初期設定を実行します。

   ```sh
   python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT
   ```

4. 起動後、Wi-Fi などの設定を CoreS3 本体で再入力します（[本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)）。

### 3. 書き込み結果の確認

1. コマンドが `Initial setup completed.`（`setup` 時）、`Updated host application.`（`update` 時）、または `Booted mod_a/mod_b, generation ...`（`mod.py install` 時）を出力して終了することを確認します。`firmware.py` は `verify-flash` による検証後に自動で再起動します。
2. CoreS3 に `Stack-chan[・＿・]` の起動スプラッシュ画面が約 3 秒間表示されたあと、顔画面へ遷移することを確認します。
3. 必要に応じてシリアル出力（115200 bps）を確認し、`mod-boot: ready slot=mod_a generation=1`（`update` / `mod.py install` 時は動作中のスロット・世代）が出ていることを確認します。

## Moddable（JavaScript）版や工場出荷ファームウェアへ戻す場合（フラッシュ全消去が必要）

> [!CAUTION]
> パーティション構成に互換性がないため、Moddable（JavaScript）版や M5Stack 工場出荷ファームウェアへ戻す際はフラッシュ全体の消去が必要です。**C++ 版の設定・サーボ校正値・MOD は自動移行されず完全に消去されます。** 必要な値を控え、戻したあとの再設定・復旧見通しを確認できない場合は実行しないでください。

- **Moddable（JavaScript）版へ戻す場合**: [Web ファームウェア書き込み](https://stack-chan.github.io/stack-chan/web/flash/)で **M5StackChan CoreS3**（または **M5Stack CoreS3**）を選び、**「フラッシュ全体を消去してから書き込む」**を有効にして書き込んでください。
- **M5Stack 工場出荷ファームウェアへ戻す場合**: M5Stack 公式ドキュメントの手順に従い、M5Burner で復元してください。

## 次のステップ

- [ビルドと書き込み](./flashing-firmware_ja.md)
- [環境構築](./getting-started_ja.md)
- [本体設定と Web ブラウザーからの BLE 設定](./setting-preferences-web_ja.md)
- [C++ MOD SDK の手順とサンプル一覧](../../../../sdk/README.md)
