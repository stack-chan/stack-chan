# chatgpt の WebSocket、Responses、辞書音声を実機で確認する

Windows を文字起こしの WebSocket 対向と Responses のローカル HTTP サーバーにする。通常の `chatgpt` と同じゲストソースを使い、Responses の接続先だけを診断ビルドで LAN 内に向ける。API キーは不要。対向は認証ヘッダーを受信すると試験を失敗させる。音声認識そのものはこの試験に含まない。

1. 同じ Wi-Fi 上にある PC と CoreS3 の IPv4 アドレスを確認する。PC の LAN アドレスで TCP 8080 と 8518 を使用する。
2. 配布用 MOD のビルド環境で、リポジトリ直下から `python3 firmware/ports/esp_idf/tests/chatgpt_hil/run.py packages --bind <PCのLANアドレス> --out <出力先>` を実行する。Windows 側で同じ出力先を参照できるようにする。
3. ホストを `CONFIG_STACKCHAN_SERVO_DRIVER="none"`、`CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y` でビルドする。Windows の Python に pyserial、esptool、websockets 15 を用意する。
4. Windows で `python firmware/ports/esp_idf/tests/chatgpt_hil/run.py run --bind <PCのLANアドレス> --device <CoreS3のLANアドレス> --port COM12 --out <出力先> --host <診断ホスト.bin> --table <partition-table.bin> --sdkconfig <同じビルドのsdkconfig> --original-mod <元の会話.scmod> --original-slot mod_b --original-generation 47` を実行する。ポート、元の MOD、その世代は対象機に合わせる。

対向はテキストフレーム、バイナリフレーム、テキストフレームの順で3件を送る。2件目だけ HTTP 503 を返し、当該ターンに返答が送られず、3件目のリクエストが失敗した発話を含む履歴を送り直すことを確認する。成功時は日本語 SSE を13バイトごとの HTTP chunk に分ける。返答の文ごとに WebSocket の assistant メッセージとスピーカーの出力計数を照合する。

COM12 では「こんにちは」「元気」「はい」「どうぞ」の入力が順に16,755、9,171、7,659、10,707サンプルだった。チェックイン済み辞書を使って PC の KoeSynth で合成した各文のフレーム数と一致した。端末の48 kHz出力は33,510、18,342、15,318、21,414サンプルで、全4文とも非無音かつアンダーラン0。実プロバイダによる文生成と人による音質評価は未確認。

試験前に factory、MOD の両スロット、NVS、PHY、音声辞書を Windows DPAPI で退避する。セットアップ用 MOD が一時的に `tts/host` を設定する。試験後は NVS を含む元の6領域を復元し、実読み取りと元の起動スロット・世代を照合する。
