# M5StackChan Find Hub 実験

CoreS3 に単独で書き込む実験用ファームウェア。標準 Host の代わりに起動する。初回の無線はオフ。製品資格情報がないビルドでも、画面、スピーカー、GATT と暗号の検査ができる。

## セットアップ

Moddable 10.1.1 と、このリポジトリの ESP32 用開発環境を使用する。以下は X1 のシェルで `firmware/` をカレントディレクトリにした例。SDK パッチは専用の SDK チェックアウトに適用する。

```sh
npm ci
node --test experiments/find-hub/*.test.mjs
git -C "$MODDABLE" apply --check "$PWD/experiments/find-hub/privacy-moddable.patch"
git -C "$MODDABLE" apply "$PWD/experiments/find-hub/privacy-moddable.patch"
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
| Hold 2s: identify | 識別モードを 5 分間開く |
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
