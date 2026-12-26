# mimic の2台実機試験

送信側は CoreS3 の M5Base、受信側も M5Base を使う。両方に元の ESP-IDF ホストと起動できる MOD が必要。送信側は元の会話 MOD パッケージを指定し、バックアップ時に実機の WASM と照合する。

2台には同一の試験ホストを書き込む。通常の Wi-Fi 初期化は停止する。`mimic_main` の DNS-SD claim で送信側がアクセスポイントになり、`mimic_follow` の discover で受信側がステーションになる。WPA2 の SSID とパスフレーズはビルドごとに生成する。ステーションの接続設定は RAM に置き、アクセスポイントは1台の接続を受け付ける。Wi-Fi 設定と PHY 校正の NVS 保存は無効にする。

### ビルド

ESP-IDF 5.5.2 と wasm32 用 clang++ を有効にし、リポジトリのルートから実行する。`--work` はリポジトリ外の新規ディレクトリを指定する。生成するホストはこの実機試験専用である。

```bash
testdir=firmware/ports/esp_idf/tests/mimic_pair_hil
python3 firmware/ports/esp_idf/prepare.py
python3 "$testdir/build.py" --source "$PWD" --work "$HOME/.cache/mimic-hil-build" --out "$HOME/.cache/mimic-hil-bundle"
python3 "$testdir/test_run.py" firmware/ports/esp_idf/tools
g++ -std=c++17 "$testdir/test_guard.cpp" -o "$HOME/.cache/mimic-hil-build/test-guard"
"$HOME/.cache/mimic-hil-build/test-guard"
```

### 実行と復元

例では送信側が COM12、受信側が COM6。Windows で pyserial と esptool が使える Python を選び、ビルドした `bundle` を指定する。受信側の首と配線が自由に動く状態で実行する。試験中のタッチは不要。

```powershell
$runner = 'firmware/ports/esp_idf/tests/mimic_pair_hil/run.py'
$bundle = 'C:/path/to/mimic-hil-bundle'
$backup = Join-Path $env:LOCALAPPDATA ("StackchanHIL/" + [guid]::NewGuid())
$common = @('--tools','firmware/ports/esp_idf/tools','--sender','COM12','--receiver','COM6','--backup',$backup)
python $runner run @common --bundle $bundle --conversation firmware/ports/esp_idf/build/packages/lan-dialogue-core-fixed.scmod
```

書き込み前に2台ともパーティション表が一致することを確認し、各機体の MAC、元の採用スロットと世代、アプリ・両 MOD・NVS・PHY・音声辞書を個別に保存する。`$backup` には設定値を含むのでローカルの利用者専用ディレクトリに置く。試験では非採用スロットとアプリ領域だけを交換する。終了時は各バックアップを同じ MAC の機体と照合して復元し、6領域の SHA-256 と元のスロット・世代の ready を確認する。NVS などの保護領域に変化があれば復元後も試験失敗として記録する。

PC の電源断や USB 切断で自動復元が完了しなかった場合、同じ `$backup` を使って実行する。

Windows では6領域のバックアップを機体ごとに DPAPI の CurrentUser で保護する。復元には同じ Windows ユーザーを使う。ROM との接続を一連の転送で再利用し、1 KiB の応答ごとに確認を返しながら8 KiB単位で読み出す。転送が切れた場合は再列挙後に同じ MAC を確認し、中断したブロックから読み直す。その機体に書き込んだホストの元ファイルを `--sender-host-hint` または `--receiver-host-hint`、配布辞書を `--dictionary-hint` に指定できる。64 KiBごとの機体側MD5と一致した区間だけを採用し、領域全体のMD5も機体と照合してから暗号化する。

先に一方の機体を退避する場合は `prepare-receiver` または `prepare-sender` を使う。その後の `run` は実機の元スロット、世代、全領域の内容が保存時から変化していないことを両端で検査する。USB 再列挙後に PC 側の受信が始まったことを合図してから各無線インターフェイスを立ち上げる。試行ごとの `trial-*` ディレクトリに数値証跡を保存する。

```powershell
python $runner restore @common
```

### 実測値の読み方

- COM12 は両軸のトルク解除 ACK を受けてからエンコーダーを読む。送信側での目標値書き込み・トルク有効化を検出すると失敗する。送信した姿勢 TXT と受信した TXT の CRC を照合する。
- COM6 では両軸の実測生値、目標、個体の指令範囲を記録する。元の目標が12ステップ以上離れている場合、各軸を1段10ステップ以下、250 msの指令で準備位置へ移す。準備位置は可動域端から9ステップ以上内側に置く。最初の指令を書いてからトルクを有効化し、各段で位置を14回読む。通信・サーボ異常、範囲逸脱、終点誤差3ステップ超過、目標への追従停止を検出した場合は両軸を解除して給電を切る。外部ドライバーを選択している機体は対象外。
- 100 ms の指令1回に対し、約20 ms以上の間隔でエンコーダーを10回読む。各実測点の範囲、初期実測からの偏差14ステップ以内、終点誤差3ステップ以内、両軸の解除 ACK と電源 OFF を検査する。観測結果はサンプリングした時点の値である。結果の `measured_displacement` が 0 の軸は静止の観測として扱う。
- 判定には元MODの100 ms指令を1回だけ使う。準備移動と同じ方式でCOM6を初期位置へ戻し、軸ごとの誤差3ステップ以下を検査する。異常を検出した場合は以後の駆動を中止する。`receiver-evidence.json` は準備の各段、測定10点、復帰の各段を区別する。成功時の `measurements.json` には送信元の生値と受信側の実変位も残る。最後に双方のファームウェアを元に戻す。
