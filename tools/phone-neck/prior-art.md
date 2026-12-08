# CoreS3とブラウザの通話PoCの記録

## 同時通話を試したPoC

`moddable-webrtc`には、CoreS3をoffer側、ブラウザをanswer側にして、両者の音声を同時に送るESP-IDF実装がある。検証タグは`webrtc-audio-duplex-proof-2026-05-18`、コミットは`167e54d`。ブラウザはCoreS3のofferを適用した後、音声transceiverにマイクを割り当ててanswerを返す。CoreS3は受信した音声をスピーカーへ書き込み、送信用音声を`esp_peer_send_audio`に渡す。[CoreS3のソース](https://github.com/meganetaaan/moddable-webrtc/blob/167e54d19a98e4ee104f007c308c10b86397e76f/firmware/esp-idf-datachannel/main/main.c)・[ブラウザのソース](https://github.com/meganetaaan/moddable-webrtc/blob/167e54d19a98e4ee104f007c308c10b86397e76f/src/browser-probe.js)

| 試験 | 過去の実機記録 |
| --- | --- |
| 同一LANのWindows Chrome | ブラウザがCoreS3からDataChannelのpongと生成音声のRTPを受信した。端末ログは音声2,000フレーム送信、ドロップ0件を記録している。[PR #13の実機ログ抜粋](https://github.com/meganetaaan/moddable-webrtc/pull/13) |
| TURN接続 | 5GスマホでのDataChannelのpongと音声RTPの増加を報告している。シリアルログには、接続に失敗した試行のDTLSエラーと受信タイムアウトもある。[5G試験の記録](https://github.com/meganetaaan/moddable-webrtc/issues/18)・[DTLSのUSBログ抜粋と再試験](https://github.com/meganetaaan/moddable-webrtc/pull/13#issuecomment-4470780565) |
| 双方向音声 | relay指定のブラウザでanswerが`sendrecv`になり、受信・送信パケットが増えた。同じ試行でDataChannelのpongも届いた。著者は、本体の物理マイクを音源と特定するための同時刻のシリアルログが別途必要と記している。[ブラウザログ](https://github.com/meganetaaan/moddable-webrtc/issues/14#issuecomment-4478338227) |
| 耳で聞いた品質 | スマホの声が本体スピーカーから本体マイクに回り込むエコーを報告している。スピーカー単体の試験でもノイズが聞こえた。USBログには書き込みタイムアウト0件とある。[通話時の聞き取り](https://github.com/meganetaaan/moddable-webrtc/issues/18)・[スピーカー単体のUSBログ抜粋と聞き取り](https://github.com/meganetaaan/moddable-webrtc/issues/19#issuecomment-4483980831) |

現行Hostの試験にも、offerを適用してからマイクを割り当てる順序と、両方向のRTP・DataChannelの応答・聞き取りを別々に記録する方法を使える。上表は別のESP-IDFファームウェアでの記録で、今回の首操作や現行Hostでの通話品質は未測定。

## 交互に話すPoC

`suburi-m5stack-webrtc`の`55896fd`は、同一LANのCoreS3とChromeでG.711A音声を送受信する。話す側がボタンを押すとDataChannelで`PTT_BEGIN`を送り、離すと`PTT_END`を送る。実機で交互に話せたことと、本体マイクのゲイン設定が必要だったことは開発記録にある。リポジトリの当該コミットにはUSBログファイルが見当たらず、同時発話の聞き取り試験も記載されていない。[PTT制御のソース](https://github.com/meganetaaan/suburi-m5stack-webrtc/blob/55896fd781330b3f264e2b6efdbb7edc03622090/main/ptt.c)・[実機確認のコミット](https://github.com/meganetaaan/suburi-m5stack-webrtc/commit/a2584e0b)・[当時の試験環境](https://github.com/meganetaaan/suburi-m5stack-webrtc/blob/55896fd781330b3f264e2b6efdbb7edc03622090/README.md)
