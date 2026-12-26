# M5Base の首サーボ設定を読み取る

この試験は、アプリが送った位置指令とエンコーダー実測の差について、各サーボに保存された角度制限と不感帯を調べる。通常の MOD は起動しない。M5Base の UART と PY32 のサーボ電源を使い、給電から1.5秒後に両軸のトルクが既に OFF であることを READ で確認する。各軸の角度制限、正負の不感帯、最大トルク、現在位置、負荷、電圧、温度を3回読んで給電を切る。バスに送る SCS 命令は READ（0x02）だけで、読取りエラーまたはトルク状態の不一致で測定を中止する。レジスタ定義は [FEETECH SCSCL メモリ表](https://ftservo.github.io/ftservo-wiki/reference/parameter/memory-scscl/) に従う。

## ビルドとネイティブ試験

Linux で `firmware/ports/esp_idf` の `python prepare.py` を済ませる。ESP-IDF 5.5.2 の環境で、以下を `firmware/ports/esp_idf` から実行する。それぞれの `--work` にまだ存在しないディレクトリを指定する。

```sh
python tests/mimic_pair_hil/registers/build.py --native --work /tmp/neck-register-test
python tests/mimic_pair_hil/registers/build.py --work /tmp/neck-register-firmware
```

ネイティブ試験は[ホストの ScsBus](../../../components/scs_servo/scs_bus.cpp) と模擬 UART を使用し、送信バイト列、チェックサム、複数バイトの読値、短い応答・無応答時の停止を検査する。ファームの出力は `/tmp/neck-register-firmware/build/stackchan-neck-read.bin`。

## 実機測定と復元

Windows で pyserial と esptool を使用する。対象機が通常の C++ MOD で起動できることを確認し、生成したファームを Windows から読める場所に置く。`--backup` は新規ディレクトリを指定する。次の例は Windows の `firmware/ports/esp_idf` ディレクトリから実行する。

```powershell
$tool = 'tests/mimic_pair_hil/registers/device.py'
python $tool --port COM6 --backup C:/temp/neck-register-trial --image C:/temp/stackchan-neck-read.bin
```

試験は6領域を Windows の CurrentUser DPAPI で暗号化して退避し、factory に試験用のアプリを書き込む。測定終了時と例外時には6領域の復元を検証し、元の MOD のスロット・世代での起動を確かめる。実測値は退避ディレクトリの `observations.txt` に残る。同じ機体で以前に作成した6領域の退避があれば `--previous-backup` で指定できる。読取りを省く区間は機体側の MD5 と一致した場合に限る。

Windows やテストプロセスが途中で終了した場合は、同じ Windows ユーザーで以下を実行する。

```powershell
python $tool --port COM6 --backup C:/temp/neck-register-trial --restore
```
