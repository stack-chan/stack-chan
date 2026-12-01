# 公開 WebRadio の受信と再接続

対象は移植元 c8fc50f1、試験した局リストは統合先 2e6bf799 のもの。2026-12-01 に NucBox から認証なしで試験した。

Groove Salad の既定 URL は二度とも HTTP 403、本文 0 B だった。Radio Paradise の既定 URL `http://stream-tx1.radioparadise.com/mp3-128` はリダイレクトなしで HTTP 200、audio/mpeg。応答ヘッダーの公称値は 128 kbps、44.1 kHz、2チャンネル。curl は10秒の観測上限で終了した。[ヘッダーと転送量](pc.log)

PC でこのディレクトリから `python receive.py` を実行する。30秒間、受信バイト数を約5秒ごとに記録し、ソケットを閉じて3秒待ち、同じ局に新規接続する。[各時点の実測](receive.txt)。PC のネットワーク設定は操作しない。この試験で測れるのは HTTP 受信と再接続。実機の自動再試行、可聴出力、ミキサーのアンダーランは実機枠で測る。

## COM12 の実施条件と手順

COM12 の CoreS3、USB、インターネットに出られる2.4 GHz回線、退避先、約45分を見込む。実機・一時ホットスポットの割当後、機体識別子とパーティション表を確認し、factory、mod_a、mod_b、NVS、phy_init、音声辞書を個別に退避してハッシュを記録する。元MOD名・起動、設定、ホットスポットの元の状態も記録する。

既定 URL を使う計測 MOD（packages/web_radio/tests/monitor.cpp、fixture 指定なし）で Radio Paradise を選択。30秒以上の可聴再生と増加する output_frames を観測する。割当回線を一時切断し、再接続表示を記録する。回線復旧後に選局操作なしで同じ局の音が再開するまでの時刻、復帰後30秒の output_frames、停止後の状態を記録する。首への移動指令は不要。

Radio Stats の O は出力フレーム、U はリース内の累積アンダーラン。開始時、連続受信中、切断前、復帰後、停止時に採取し、各リースの末尾はシリアルの voice-render 解放行（submitted、output、peak、underruns）と照合する。別リースのカウンター同士を引かない。試験後は6領域を復元して読み戻しハッシュを照合し、元MODの起動、設定・辞書の保持、ホットスポットの原状復帰を確認する。実機結果は未取得。
