# CoreS3 内蔵サーボのうなずき追従試験

M5Base の Feetech 実機を使う。診断ホストを `CONFIG_STACKCHAN_SERVO_DRIVER="board"`、`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`、`CONFIG_STACKCHAN_TEST_NECK_TRACE=y` でビルドする。`source=BaseMotion.read_present_position` が出た機種だけが測定対象になる。ホストの配置は通常の方法を使う。以下のランナーが変更するフラッシュ領域は、起動時点で未選択の MOD スロットだけ。

原版の M5StackChan と IDF の M5Base は UART1、TX GPIO6、RX GPIO7、1,000,000 baud、yaw ID 1、pitch ID 2、PY32（0x6F）出力0の電源制御を使う。原版はドライバー接続時に電源を入れ、トルク要求時は yaw、pitch の順に書込み応答を待つ。専用の起動待ち時間はなく、SCServo の要求タイムアウトは120 ms。原版の受信器は READ/WRITE のエコーを識別して捨てる。IDF は専用UARTをエコーなしとして開き、電源投入要求が成功してから100 ms待つ。各UARTトランザクションの待ち時間は20 ms。

診断ホストは最初に電源制御の書込み結果を記録する。続いて両IDのPINGと現在位置READの結果を記録してから通常のトルク操作に進む。yaw のトルクONが失敗すると pitch のトルクONは送信を省き、両軸のトルクOFF、電源OFFの結果を個別に記録する。PY32書込みのACKは電圧測定とは別である。`Timeout` は期限内にトランザクションが完了しなかったことを示す。配線や電源の故障箇所はこの結果だけでは特定できない。

```sh
cd firmware/ports/esp_idf
python tools/mod.py build tests/neck_follow/mod.cpp -o neck-follow.scmod
python tests/neck_follow/run.py --port COM12 --package neck-follow.scmod --output neck-follow-run
```

`--output` には新しいディレクトリを指定する。ランナーは実行前の選択スロットと世代を特定し、交換先のスロット全体を保存する。1回目の Drawer 操作はトルクを入れて両軸を読み、指令を出さずにトルクを解放する。ランナーが実測した両軸の生値範囲を確認してから2回目を実行する。2回の初期角の差が0.02 radを超えた場合も中止する。

初期の yaw を維持し、pitch を0.16 radだけ動かしてから元の値に戻す。各区間の指令時間は200 ms。1区間あたり34 msタイマーで10回、両軸の現在位置を読み、静定後の到達位置も確認する。物理軸の変換は `goalFor` が担い、pitch の可動範囲は約 −85° から −5°。下向きに0.16 radの余地がある場合は正方向から始め、それ以外は負方向から始める。

`serial.log` にはドライバーが送信した生の目標、エンコーダーの生値と読取時刻が残る。`tracking.csv` には yaw と pitch の個別読取区間、pitch の終了目標に対する誤差、共通コアの半コサイン補間を比較基準とした誤差が入る。実測の pitch は、生値を元の変換係数でラジアンに直す。半コサインはソフトウェアの比較曲線であり、サーボ内部の制御則は観測していない。CSV の経過時間は指令送信完了から pitch 読取区間中央まで。既定の静定許容差は6エンコーダー刻み（約0.033 rad）。250 ms以降の最終サンプルで往復とも判定する。

MODは通常完了、エラー、途中で閉じた場合にトルク解放を要求する。ランナーは試験終了時に交換先スロットを元のバイト列に戻し、元の世代が再起動するまで確認する。PCプロセス強制終了や電源断で自動復元が完了しなかった場合は、出力ディレクトリの `slots.json` にある `offset` のスロットにだけ `original-slot.bin` を書き戻す。以前の世代は同ファイルの `previous` で確認できる。
