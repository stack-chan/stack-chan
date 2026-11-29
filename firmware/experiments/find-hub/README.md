# M5StackChan Find Hub 実験

CoreS3 に単独で書き込む実験用ファームウェア。標準 Host の代わりに起動する。初回の無線はオフ。製品資格情報がないビルドでも、画面、スピーカー、GATT と暗号の検査ができる。

## セットアップ

Moddable 10.1.1 と、このリポジトリの ESP32 用開発環境を使用する。以下は Bash で `firmware/` をカレントディレクトリにした例。SDK パッチは専用の SDK チェックアウトに適用する。

```sh
npm ci
node --experimental-vm-modules --test experiments/find-hub/*.test.mjs
git -C "$MODDABLE" apply --check "$PWD/experiments/find-hub/privacy-moddable.patch"
git -C "$MODDABLE" apply "$PWD/experiments/find-hub/privacy-moddable.patch"
git -C "$MODDABLE" apply "$PWD/experiments/find-hub/beacon-att-moddable.patch"
npm run build -- --manifest=experiments/find-hub/manifest.json
# 接続した M5StackChan のポートを確認してから実行
npm run deploy -- --manifest=experiments/find-hub/manifest.json --port=/dev/ttyACM1
```

### 正規のテスト機

Google に組み込み機器として device proposal を提出し、専用 Model ID の登録、Find Hub capability の有効化、パートナー向けテストへのアクセスを取得する。開発用認証情報は各自のモデルのものを使う。自己試験と第三者認証には別の手続きがある。[Partner Integration Guide](https://developers.google.com/nearby/fast-pair/landing-page-find-hub) · [Locator Tag Requirements](https://developers.google.com/nearby/fast-pair/specifications/devicefeaturerequirement/devicefeaturerequirement_locatortags)

承認済みの評価機では、Git 管理外のローカル manifest から、この実験の manifest を絶対パスで include する。`config.findHub` に以下を指定し、上記コマンドの `--manifest` をそのファイルに変更する。設定はイメージに埋め込まれるため、個人のテスト用イメージとビルド出力は配布しない。

| フィールド | 入力 |
| --- | --- |
| modelId | 自分の登録モデルの 6 桁の 16 進数文字列 |
| antiSpoofingKey | 同モデルの anti-spoofing 秘密鍵。32 バイトを 64 桁の 16 進数で指定 |
| manufacturer / model | Console に登録したメーカー名とモデル名 |
| calibratedPower | 校正した送信電力値、dBm |

正規 Android 検証は対象アカウント・モデルで Validator の Find Hub 自動試験を実行し、Find Hub 上の登録・探索・鳴動・削除を記録する。近傍 GATT の検査と、別の許可済み端末による位置更新は個別に記録する。[Google のアクセサリ仕様](https://developers.google.com/nearby/fast-pair/specifications/extensions/fmdn)

## 端末の操作

| 画面操作 | 動作 |
| --- | --- |
| Enable radio | 未登録なら 5 分間の受付。資格情報を持たないビルドはローカル GATT 検査用 |
| Disable radio | 広告を停止。所有者情報は保持し、再起動後も停止 |
| Test / stop sound | 本体で試聴、または鳴動中に停止 |
| Identify を 2 秒長押しし、10 秒以内にもう一度 2 秒長押し | 識別モードを 5 分間開く |
| Hold 3s: allow key recovery | 認証付き EIK 復旧を 60 秒間許可 |
| Hold 5s: erase owner | EIK、アカウント鍵、保存したアドレスを消去して無線を停止 |

EIK とアカウント鍵は正規 Seeker が発行し、デバイスは認証された書き込みから保存する。チャレンジ、広告用ソルト、NRPA の乱数源は SDK の Random。試験ベクトルの公開鍵材はセルフテスト専用。所有者情報の論理的な消去は NVS の Preference を使う。フラッシュ暗号化や消去済みセクタの物理的な残留確認は試験対象外。

## 検証の再現

- **GATT** — Bluetooth 対応の Linux PC で仮想環境に `bleak` をインストールし、`python experiments/find-hub/inspect_gatt.py <実機の現在のBLEアドレス>` を実行する。Fast Pair/DULT のプロパティと、連続した read が異なる nonce を返すことを実機で検査する。
- **広告とローテーション** — 自分のテスト機だけを RF 観測し、時刻・アドレス種別・広告種別の変化を比較する。通常はランダム化した境界で EID と NRPA が同時に切り替わる。separated 時は EID 更新時にアドレスを保持する。生の鍵・識別値を公開ログに残さない。
- **再起動と消去** — 登録後に電源を切って入れ直し、所有者が同期・鳴動できることを確認する。次に手動消去と Android からの削除を個別に行い、再起動後の無広告と旧資格情報の拒否を確認する。
- **不正追跡防止** — 非所有者のテスト端末で separated 状態の音・停止・完了 indication を確認する。識別用の操作前、操作直後、5 分経過後に識別応答を比較する。スピーカーの 60 phon は実測する。[Google の不正追跡防止要件](https://developers.google.com/nearby/fast-pair/specifications/extensions/fmdn#unwanted_tracking_prevention)
- **負荷・長時間** — 無線オフ、広告、GATT 接続、鳴動の各条件で画面輝度・電源・Wi-Fi 条件を固定する。計測器の電流、ヒープの最小空き、CPU 実行時間を記録し、24 時間をまたぐ分離状態・再接続・再起動を試す。

## 先行実装

GoogleFindMyTools の ESP32 実装と暗号モジュールを調査した。同プロジェクトは実験的なネットワーククライアントと独自のデバイス登録経路も提供する。この PoC のプロビジョニングは Google 公開の Fast Pair / Beacon Actions 仕様に基づく。[GoogleFindMyTools](https://github.com/leonboe1/GoogleFindMyTools) · [公式暗号テストケース](https://developers.google.com/nearby/fast-pair/specifications/appendix/cryptotestcases)

## 検証記録（2026-11-29、NucBox）

| 対象 | 得られた結果 |
| --- | --- |
| Node.js | プロトコル・UI・模擬ストレージを検査。チャレンジ失効、再起動相当の再読み込み、識別許可、鳴動、モーションアラーム、無線の停止を含む |
| XS の暗号処理 | Windows ネイティブ XS で実装本体をリンクして実行。SHA-256、AES、HMAC、P-256 ECDH は Google の公開ベクトルと一致。secp160r1 の EID とマスクは OpenSSL で作った独立ベクトルと一致 |
| ESP32 のビルド前段 | CoreS3 用 makefile と GATT テーブルを生成。2 サービス・5 特性。主要 JS モジュールは XS バイトコードへコンパイル成功 |
| ローカルの最終リンク | SDK が要求する ESP-IDF 6.1 に対し、NucBox の IDF は 6.0.2。インストール済み Xtensa コンパイラも Windows エラー 623 で起動できず |
| USB・実機 | COM6 に Espressif USB Serial/JTAG (303A:1001) を確認。esptool と pySerial はポートを開く段階で Windows エラー 5（アクセス拒否）。書き込み前に停止。電波上のパケット、Android 登録・探索・鳴動、実機 NVS、音圧、IMU 感度、長時間稼働、CPU・ヒープ・消費電力の実測値は未取得 |

Windows XS の再現は `node scripts/run-mcconfig.mjs -m -p x-cli-win -t build experiments/find-hub/crypto-xs/manifest.json`、続いて `dist/bin/win/release/findhub-crypto-check.exe` を実行する。BLE スキャンと Wi-Fi の競合を検査する別ビルドの手順は [coexist.md](coexist.md) にある。

標準 SDK の BLEServer、GATT 生成、暗号・楕円曲線演算、Preference、Piu、AudioOut を利用した。SDK 向け差分は、NimBLE の NRPA 指定と、対象特性で JS の検証結果を ATT ステータスとして返す処理の 2 点。両パッチの適用を 10.1.1 のソースで確認した。長いフラッシュ書き込み中の ATT 待ち時間と通知の順序は実機で確認する必要がある。
