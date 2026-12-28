# 本体設定と Web ブラウザーからの BLE 設定

[English](./setting-preferences-web.md)

CoreS3 向け C++ ホストは、[ｽﾀｯｸﾁｬﾝ Web 設定ツール](https://stack-chan.github.io/stack-chan/web/preference/)と同じ BLE 設定プロトコルを実装していますが、**初期 MOD (`default_behavior`) の設定画面では BLE 経由の設定受付を自動で開始しません**。設定したい項目に応じて次の手段を使い分けてください。

## 設定手段の比較

| 設定手段 | `default_behavior` のままで利用可能か | 設定できる主な項目 |
| --- | --- | --- |
| 本体のタッチ設定画面 | 利用可能 | Wi-Fi、音量、タイムゾーン、表示言語 (`ja` / `en` / `zh-CN`) |
| Web ブラウザー設定（BLE `STK`） | MOD が `stackchan::preferenceBle::open()` を呼ぶ場合のみ | NVS 19 キー（Wi-Fi、UI、サーボ、TTS、AI、MCP、タイムゾーン） |
| Kconfig (`idf.py menuconfig`) | 利用可能（ビルド時設定） | フォールバック Wi-Fi、SNTP サーバー、サーボドライバー選択 (`CONFIG_STACKCHAN_SERVO_DRIVER`) |
| MOD API (`stackchan::Preference`) | 自作 MOD から利用可能 | 任意の NVS ドメイン・キー |

> [!IMPORTANT]
> Moddable 版とは異なり、C ボタンや画面を押しながら起動しても BLE 設定モードには入りません。本体の設定画面は、起動直後のスプラッシュ画面（3 秒間）にある「設定」ボタンから開きます。

## 方法 1: 本体のタッチ画面から設定する（`default_behavior` での推奨手順）

初期設定や別 MOD 導入前の接続設定は、まず `default_behavior` の画面上で行います。

1. `default_behavior` が入った CoreS3 を起動（またはリセット）します。
2. `Stack-chan[・＿・]` のスプラッシュ画面が表示されている間（約 3 秒間）に、右下の**「設定」**をタップします。
3. 設定したい項目を選びます。
   - **Wi-Fi**: 「スキャン」から接続先 SSID を選び、画面キーボードでパスワードを入力します。未接続時は右側のボタンが**「オフライン」**となり、確認画面から**「消去して起動」**を選ぶと保存済みの Wi-Fi 情報を消去してオフライン起動できます。すでに接続済み（オンライン）のときは同じボタンが**「起動」**に変わり、オフライン設定画面には進まずそのまま通常起動します。
   - **音量**: スライダーを操作して離すと保存されます。
   - **タイムゾーン**: 一覧から都市・タイムゾーンを選択します。
   - **言語**: `日本語` (`ja`)、`English` (`en`)、`简体中文` (`zh-CN`) から選択します。
4. 戻るボタンでスプラッシュ画面に戻り、通常起動を続けます。

### 本体設定の確認

- 設定画面を閉じたあと、表示言語やステータスバーの時刻が反映されていることを確認します。
- CoreS3 を再起動し、保存した Wi-Fi へ接続されること（または消去後にオフラインで起動すること）を確認します。

## 方法 2: Web ブラウザーから BLE で設定する（対応 MOD 実行時）

C++ ホストは Nordic UART Service（Service UUID `6e400001-b5a3-f393-e0a9-e50e24dcca9e`、RX `6e400002-...`、TX `6e400003-...`）をデバイス名 **`STK`** でアドバタイズでき、`https://stack-chan.github.io/stack-chan/web/preference/` と互換性があります。

### 前提

- Web Bluetooth API に対応したブラウザー（Chrome または Edge）
- NimBLE が有効な C++ ホスト（[`sdkconfig.beacon.defaults`](../../sdkconfig.beacon.defaults) により既定で有効）
- [`stackchan::preferenceBle`](../../../../sdk/core/include/stackchan/preference_ble.hpp) を明示的に呼び出す MOD が動作していること:
  - `stackchan::preferenceBle::open()` を呼ぶと **`STK`** のアドバタイズと **5 分間（300 秒）の書き込み受付ウィンドウ**が開始されます。
  - `stackchan::preferenceBle::poll()` を定期的に呼び出して受信 JSON を反映し、`sc_pref_ble_status`（`connected` および変更フラグ `SC_PREF_LANGUAGE_CHANGED`、`SC_PREF_VOLUME_CHANGED`、`SC_PREF_TIMEZONE_CHANGED`）を確認します。
  - 完了後に `stackchan::preferenceBle::close()` で終了します。

### 手順

1. 動作中の MOD で `stackchan::preferenceBle::open()` を実行し、BLE 設定受付を開始します。
2. Chrome または Edge で `https://stack-chan.github.io/stack-chan/web/preference/` を開きます。
3. **「BLEで接続」**を押し、デバイス一覧から **`STK`** を選択します。
4. `open()` から 5 分以内に設定項目を編集し、**「設定を保存」**を押します。
5. ブラウザーに「設定を更新しました」と表示されるまで待ちます。

### BLE 設定の確認

- ブラウザー上でエラーなく更新完了が表示されることを確認します。
- 実機側で、`preferenceBle::poll()` が接続中 `connected != 0` を返し、`ui.language` / `tts.volume` / `time.timezone` 更新時に各変更フラグが立つこと、または [`stackchan::Preference::get`](../../../../sdk/core/include/stackchan/preferences.hpp) で値が読み出せることを確認します。

## 対応キーと制限事項

C++ ホスト側の受信実装（[`preference_receiver.hpp`](../../../../runtime/preference_receiver.hpp) および [`stackchan_preference_ble.cpp`](../../target/stackchan_preference_ble.cpp)）には次の仕様と制限があります。

### 対応している 19 キー

| 分類 | C++ ホストが受け付けるキー | 補足 |
| --- | --- | --- |
| Wi-Fi | `wifi.ssid`, `wifi.password` | NVS（`stackchan_cfg` および `wifi`）に保存。未認証 BLE ではパスワードを読み戻しません |
| UI | `ui.type`, `ui.language` | `ui.language` 更新時に `SC_PREF_LANGUAGE_CHANGED` を通知 |
| サーボ | `driver.type`, `driver.baudrate`, `driver.offsetPan`, `driver.offsetTilt` | `driver.type` は `CONFIG_STACKCHAN_SERVO_DRIVER="preferences"` 時のみ書込可。`driver.baudrate` は現行 Web UI に専用欄なし |
| 音声合成 | `tts.type`, `tts.host`, `tts.port`, `tts.token`, `tts.volume`, `tts.voice`, `tts.speed` | `tts.volume` 更新時に `SC_PREF_VOLUME_CHANGED` を通知。`tts.speed` は現行 Web UI に専用欄なし |
| AI / MCP | `ai.token`, `ai.context`, `mcp.token` | 未認証 BLE ではトークンを読み戻しません |
| 時刻 | `time.timezone` | 更新時に `SC_PREF_TIMEZONE_CHANGED` を通知。現行 Web UI には専用欄なし |

### 非対応キーとセキュリティ制約

- **Muse 関連キーは非対応**: Web 設定画面の `ai.geminiToken` と `muse_sdk.sdk_token` は C++ ホストのキー一覧に含まれず無視されます。
- **機密値の読み戻し制限**: `wifi.password`、`ai.token`、`mcp.token`、`tts.token` は、BLE 接続が暗号化かつ認証済みでない限り通知されません。通常の Web Bluetooth 接続では保存済みでも空欄として表示されます。
- **`driver.type` は既定で読み取り専用**: ホストを `CONFIG_STACKCHAN_SERVO_DRIVER="preferences"` でビルドしていない場合、`driver.type` には `"readOnly": true` が返り書き込みは無視されます。サーボドライバーの切替方法は [ビルドと書き込み](./flashing-firmware_ja.md#サーボドライバーの選択-config_stackchan_servo_driver)を参照してください。
- **受付時間・サイズ上限**: 書き込み受付は `open()` から 5 分間（`300000 ms`）で閉じます。受信 JSON バッファー上限は 4096 バイト、分割受信のタイムアウトは 3 秒です。

## 次のステップ

- [ビルドと書き込み](./flashing-firmware_ja.md)
- [MOD 実装ガイド](../mod/implementation-guide_ja.md)
- [MOD SDK・ABI 概要](../mod/api_ja.md)
- [C++ MOD SDK の手順とサンプル一覧](../../../../sdk/README.md)
