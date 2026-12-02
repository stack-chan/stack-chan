# 元の examples と C++ MOD の対応

移植元は `feat/mod-hand-prop-gestures` の `c8fc50f1`。43ディレクトリのうち、42件に実行用の入口があり、`provider-dialogues` は他の MOD が使うモジュール集である。

2026年12月1日時点で、元の42件すべてを独立した `.scmod` にビルドできた。各 MOD の対応機能と実機試験の範囲を以下に示す。調べたローカルの初回・更新用 ZIP の同梱 MOD はどちらも `default-behavior.scmod` で、各 example をまとめた配布物は確認できていない。

各例の公開 API、資源の所有者、終了処理と既存試験の対応は [SDK 照合表](sdk-contracts.md) にまとめた。

## ビルドできた42件

PC 欄の「ゲスト」はビルドした WebAssembly の実行、「描画」はレンダラや画素の参照試験を表す。空欄相当の「未確認」は、この MOD を対象にした成功記録を確認できなかった範囲。実機の個別条件は[移植検証記録](port-status.md)にある。

| 元 example | C++ パッケージ | PC で確認した範囲 | 実機で確認した範囲・残件 |
|---|---|---|---|
| ai_stackchan | ai_stackchan | 通常ゲストを wasm3 で実行。タッチと物理 A ボタンの各入口で14往復し、直近12ターンの履歴、押し直しによる中断、日本語のカメラツール結果を照合 | COM12 と LAN の HTTPS 試験サーバーで PTT を2往復。マイク、表情、実画像を使うツール、音声出力と Drawer の終了操作を確認。外部プロバイダーと聴感は未確認。[操作と試験条件](../../../../packages/examples/ai_stackchan/README.md) |
| chat_audioio | chat_audioio | OpenAI Realtime、Deepgram、Gemini Live、Hume、ElevenLabs の5形式を実 WASM で検証。指定 ID の利用、管理処理の明示的な有効化、失敗時の音声解放を確認 | COM12 と LAN の試験用プロバイダーで5形式を確認。Gemini・Hume・ElevenLabs は各1,600サンプルを入力し、合成音の出力は各17,760フレーム（48 kHz）、アンダーラン0回。Humeは48 kHzの分割音声を10回再生し、各50,400フレーム、アンダーラン0回。外部サービス接続・室内音声の明瞭度は未確認。[音声 I/O 実機試験](../../../../packages/examples/chat_audioio/README.md) |
| codex_voice | codex_voice | USB EVENT 対向、通常ゲスト、Drawer と頭部スワイプからの開始・停止、要求 ID を保つ再試行、古い応答の棄却を確認 | COM6・COM12 と PC の USB 接続で開始要求の 2.000 秒後の再送、分割応答、失敗後の再開、セッション終了時の停止要求の再送を確認。両機でタスク表示の4フレームが原版と一致。Android Dock との音声・承認操作は未確認。[実機試験](../../tests/remote_dock/README.md) |
| chatgpt | chatgpt | 実ゲストと模擬 WebSocket ピアで、文字起こしの入力、返答の文分割・送信順、実辞書による音声合成、失敗後の再受付、A/B/C ボタンと視線を確認 | COM12 の実 WebSocket で text／binary の3入力を受信。ローカル Responses の503後に次ターンが成功し、失敗行を含む履歴と4文の辞書音声を照合。全4文でアンダーラン0。外部プロバイダは未確認。[試験方法と実測](../../tests/chatgpt_hil/README.md) |
| cheerup_ble_lite | cheerup_ble_lite | 実ゲストで原版 WAV の PCM と接続・切断・後片付け | COM6 の実 BLE 書込で表情が切り替わり、3回の歓声すべてで音声アンダーラン0。サーボは無効。[測定結果](../../../../packages/examples/mediapipe_ble/README.md) |
| cheerup_ws | cheerup_ws | ローカルの WebSocket と実ゲストで姿勢の補間、表情、歓声 PCM、正常・異常切断後の再接続と解放を確認。サーボが利用できない場合も表情と歓声を確認 | COM12の実WebSocketで3回再生し、すべて音声アンダーラン0。LCDの表情と再接続を確認。サーボは無効。[ビルド・検証手順](../../../../packages/examples/cheerup_ws/README.md) |
| ai_stackchan_api | ai_stackchan_api | ローカルのプロバイダを使い、2ターン目の履歴継続、並行するチャットへの「お話中です」、プロバイダ・発話が失敗した後の再受付を確認 | COM12 で表情・発話と空トークン時のエラーを確認。LAN上でSSE正常応答、HTTP 503、SSE失敗、次の会話への復帰を検証。4件ともstream=true・store=falseで端末の履歴を送信。並行要求は72/205/65 msで応答し、各プロバイダ呼び出しは1件。3件の応答音声はアンダーラン0。外部プロバイダ・マイクは未使用。[実測](../../tests/http_server/README.md) |
| mcp | mcp | HTTP クライアントと実ゲストで認証、ツール列挙、表情、発話要求、終了時の解放を確認 | COM12 でヘルスチェック、認証、初期化、列挙、表情変更が成功。辞書付きの通常 MOD で「今日は晴れです。テストします。」の発話完了応答を確認。[実機試験](../../tests/http_server/device.py) |
| dynamixel | dynamixel | [移植元の UART 記録](../../../../packages/examples/dynamixel/README.md)と起動・タイマー更新の34フレーム、通信速度設定の4フレームが一致 | 外部 DYNAMIXEL を接続した実動作は未確認 |
| beacon_advertiser | beacon_advertiser | 実ゲストの広告更新と終了、パケットと BLE の所有権 | COM6 の Drawer から Hello、Bye、Hello を送信し、再起動後に Bye を送信 |
| beacon_scanner | beacon_scanner | 実ゲストの受信と発話要求 | COM12 が4回の操作を各1回受信。同一広告を2秒間繰り返しても再通知は0回。逆方向の通信と音声の聴取は未確認。[2台の試験記録](../../../../packages/examples/beacon_advertiser/README.md) |
| calibration | calibration | 起動、A/B押下時のオフセット保存、1秒ごとの読み取り、C押下の500 ms後のトルク解除。元例と模擬サーボへのレジスタ操作20件が一致 | 実サーボの EEPROM 保存は未確認 |
| setup_rs30x | setup_rs30x | A押下でパン軸に −10° と +10° を交互に指定。元ドライバーと UART の全バイトが一致。解放・別ボタン・他ドライバーでは送信なし | RS30X を接続した動作は未確認 |
| mediapipe_ble | mediapipe_ble | 実ゲストで v1～v4 の顔・手、元 Web 実装と SLB1 の相互運用 | COM6 の実 Nordic UART で固定追跡値を受信。笑顔・開口・手の表示と1秒後の復帰を LCD 出力で確認。カメラによる追跡は未確認。[実機試験](../../tests/hil/ble_pose_cores3.py) |
| mimic_main | mimic_main | 実ゲストと mDNS マルチキャストで名前の取得、姿勢の公開、重複名処理 | COM12 の実エンコーダー値を読み取り、トルクを解除したまま COM6 へ送信 |
| mimic_follow | mimic_follow | 実ゲストが姿勢 TXT を解釈して100 msの目標を生成 | COM6 で姿勢の受信と目標生成を確認。位置合わせの追従誤差で両軸を停止し、元 MOD の100 ms指令による実移動は未検証。[実測記録](../../tests/mimic_pair_hil/RESULTS.md) |
| avatar-dsl | avatar_dsl | XS と Linux の共通エンジンでクリップ・描画を画素照合 | COM12 で3顔と再登録を照合。任意のユーザー定義の網羅は対象外 |
| drawer_screen | drawer_screen | wasm3 で Ready／Hello!、戻る、タイマー破棄、再表示 | COM12 で LCD CRC と旧イベント破棄 |
| face | face | 通常ゲストを wasm3 で起動し、タイマーイベント39回を入力。背景色18色を原版の HSL→RGB565 の結果と比較し、4表情と吹き出しの文・座標、眠気エモーティコンの位置・解除、周期の折り返し、終了時の消去を確認 | COM12 で原版の表情、吹き出し、位置付きエモーティコンを画素照合 |
| face_tracker | face_tracker | ゲストで UnitV2 応答と視線更新 | COM12 と LAN の UnitV2 互換 fixture。実物 UnitV2 は未確認 |
| hand_props | hand_props | 通常ゲストを wasm3 に読み込み、原版と同じ顔タップで全14種の選択・周回・解除・再起動を照合。原版 XS の全64コマと各アニメーションの周回後の先頭コマが、320×240 の全画素で一致した。[再現手順](#hand_props-の-pc-試験) | COM12 への導入記録あり。14種の個別画素比較は別の expression_gallery MOD で実施 |
| hello_balloon | hello_balloon | 通常ゲストを wasm3 で起動。挨拶の全文を照合し、顔タップ後の表示保持と終了時の消去を確認 | COM6・COM12 の通常版で「Hello from a MOD!」の文字と空白を識別する76画素が、顔タップ前後とも一致。[実機操作](../../tests/hil/hello_balloon_cores3.py)。COM12 では別の試験用ギャラリーで日本語の折返し・置換・消去を確認 |
| image_avatar_lite | image_avatar_lite | 元 PNG を合成した参照画素 | COM12 で4表情、口とまぶたの転送画素を照合 |
| light | light | wasm3 で物理 A/B/C、Drawer、両者混在、失敗時の片付け | COM6・COM12 で Drawer と頭部 LED 12個への更新 ACK。COM12 は赤・緑・消灯・虹・青・赤の順で照合。発光の目視と物理 A/B/C は未確認 |
| lip_sync | lip_sync | ゲストでマイク入力と口の応答 | COM12 で静音・検査音・停止時の口の開き |
| local_peer_hello | local_peer_hello | 2つの wasm3 ゲストで探索、ACK、吹き出し、停止 | COM6・COM12 の ESP-NOW で役割を交代し、両方向各3通の連番を LCD 転送画素で照合。受信停止後7秒間の表示維持と無線解放を確認。原版と同じ Drawer の「停止・送信・受信」に移した後も、両機の送受信表示と停止を[2台試験](../../tests/hil/local_peer_hello_cores3.py)で再確認 |
| localized_drawer | localized_drawer | 実 wasm3 とホストの Drawer で検証。既存の項目を保って日本語・英語・簡体字の「言語」ボタンを1個追加し、選択で閉じる。原版と同じく顔を押しても言語は変わらず、MiniApp の追加は0件 | COM12 の標準設定画面で言語を選び、同じ通常 MOD を起動。顔タップ→Drawer→「言語」を選んで閉じる操作を各言語2回行った。右側160×240画素の転送CRC32は毎回PCの参照描画と一致した（日本語 `dfd1e127`、英語 `fc3c540d`、簡体字 `9ea7197e`）。[実機試験](../../../../packages/examples/localized_drawer/check_cores3.py) |
| look_around | look_around | ゲストで向きの変更・停止 | このゲストによる実角度測定は未確認 |
| m5stackchan_smoke | m5stackchan_smoke | wasm3 で7段階の中断、姿勢・タイマー・LED の失敗、旧イベント | 専用ゲストと実サーボ・LED を組み合わせた一連の結果は未確認 |
| media_player | media_player | 日本語・英語の Podcast、エピソード一覧、ラジオ、放送局一覧を XS と LVGL で照合し、アプリ領域の全501,760画素が一致。実ゲストの改ページ、選択、音量変更、5秒ごとの見回し要求を確認 | COM12 で日英8画面の描画、改ページと戻る、再生中の RSS 取得、選局、音声の切替と停止を確認。首の実移動は未確認。[測定値](#com12-での-media_player-検証)・[実機試験](../../tests/hil/media_suite_cores3.py) |
| mini_app_sample | stackchan_jump | ゲームロジック、2ゲームのゲストから JUMP 起動・タッチ | COM6・COM12 で離陸・着地・戻る・再起動。元の名称は「ｽﾀｯｸﾁｬﾝ JUMP」 |
| mini_app_ui_sample | mini_app_ui_sample | 実 wasm3 で選択・トーストの期限・About・Exit を操作。k8x12 に置き換えた原版 XS と LVGL の表示領域320×196画素を初期・About 押下・トースト・期限後・ダイアログの5状態で照合。[比較試験](../../../../packages/examples/mini_app_ui_sample/pixels.py) | COM6 の LVGL 版で Forest 選択、トースト消去、About の押下色とドラッグ取消、ダイアログ外のタップの無効化、Close の押下色と Exit による顔への復帰を確認。[実機操作](../../tests/hil/ui_playground_cores3.py) |
| minimal_voice | minimal_voice | 実wasm3で2ターン・履歴・失敗時の解放。CoreS3でResponses/Speechを2往復 | [実機記録と再現手順](../../../../packages/examples/minimal_voice/README.md)。外部OpenAIへの接続は未測定 |
| monologue | monologue | 通常ゲストの無作為選択で原版30台詞、順送りの検査用ゲストで同じ30台詞を照合。実辞書によるネイティブ合成を基準に使用 | COM12 で同じ MOD の選択順を固定し、30件の出力長が個別に基準と一致。24 kHz で計1,610,970サンプル、48 kHz で3,221,940出力フレーム。ピーク156～619、アンダーラン0回。[台詞別の実測](../../../../packages/examples/monologue/cores3-results.tsv) |
| openai_live_webrtc | openai_live_webrtc | 原版JS 30件、signaling・実Wasm 3件、PC間のTLS/DTLS-SRTP・双方向Opus・ordered SCTP 2件が合格 | COM12でローカル対向との双方向Opus、口パク、ミュート・解除、終了を確認。実サービス未接続。Decisions による表情変更と終了時の復帰を確認。WakeNetの合言葉で実機の会話開始を確認 |
| podcast | podcast | 単体の実 WASM が `podcast` だけを登録。英語・日本語のプレーヤーと一覧を原版の画素と照合。ローカル HTTP で RSS、選曲、再生・一時停止・再開、画像の代替・取消を確認 | 旧単体版は COM12 で RSS 取得、顔に戻った後の再生、途中停止、回線切断、再生再開、自然終了を確認。4回ともアンダーラン0回。新単体版でもCOM12の画像表示・再入場・停止・切断・自然終了を確認。公開番組の到達性は未確認 |
| stackchan_catch | stackchan_catch | wasm3 で操作・得点・失敗・再開 | COM6・COM12 の単体版で得点0→1→2→3、3ミスで終了、中央タップで再開し顔へ復帰。[実機操作](../../tests/hil/catch_cores3.py) |
| stackchan_minigames | stackchan_minigames | ゲストから JUMP/CATCH の2件を選択、終了・再入場 | CoreS3 で2ゲームの一覧・起動・入力・戻る |
| unit_temperature | unit_temperature | ゲストで SHT3x の値、CRC の部分的失敗、未接続 | 実物の温湿度ユニットとの照合は未確認 |
| voice_path_check | voice_path_check | 直接 Responses・Chat Completions の実ゲストで6ターン、4ターン履歴の入れ替え、中断、期限切れ。WebSocket 5形式と XiaoZhi v1 は接続・録音・再生・終了を確認。WebRTC の client は128発話断片・8,192 UTF-16単位の履歴でも実行予算内 | COM12 と LAN の HTTPS 対向で直接2形式を各2往復。前の問答本文を保持し、各形式96,000出力フレーム。WebSocket 5形式も各2往復で各72,000出力フレーム、再生中19.93～20.01 FPS、最長57.470 ms。XiaoZhi は上り6パケットを独立に復号し、下り37,440出力フレーム。これらの経路はアンダーラン0回。WebRTC の none・hosted・client は実マイク検査音を順に30・24・17パケットで検出し、Drawer で停止。client は重複委譲に対し独立 HTTPS 要求・対応する返信が各1件。WebRTC の音切れと FPS、全方式の聴取・公開サービス接続は未検証。[直接接続・WebRTC](../../../../packages/examples/voice_path_check/tests/README.md)・[WebSocket](../../../../packages/examples/voice_path_check/websocket/README.md)・[XiaoZhi](../../tests/xiaozhi/README.md) |
| rfid | rfid | 実ゲストで Drawer の周期選択・対象確認・明示的な書き込みと読み戻し。模擬チップでタグ着脱、書込み失敗後の再試行、読み取り専用の拒否 | COM6 の ST25R3916 を Drawer から起動・停止。250 ms設定で5.47秒間に20回、1000 ms設定で5.49秒間に5回ポーリングに成功。実物タグの検出・読み書きは未確認 |
| web_radio | web_radio | ローカル HTTP と wasm3 で選局・再生 | COM12 で約128 kbpsの試験配信を受信。Drawer から選局・停止し、切断後に同じ局へ再接続した。3回の再生でアンダーランは0回。外部配信元の継続受信は未確認 |

ビルド手順は [SDK のパッケージツール](../../tools/mod.py)にある。`media_player` はパッケージ付属の `build.py` で URL を指定し、`voice_path_check` は [サービス接続先を定めるビルダー](../../../../packages/probes/https_pcm/build.py)を使う。`podcast` は `packages/examples/podcast/xml/yxml.c` もリンクする。ビルド成果物とシリアルポートのポート名だけでは操作成功を判定していない。



### OpenAI Live のCoreS3実機試験

通常の `openai-live.scmod` をCOM12に入れ、試験ホストではTLS接続先をLAN上のaiortcに固定した。試験中は保存済みトークンを読まず、サーボは `none`。PCのスピーカーから421 Hzを流し、対向からは733 Hzの音と無音を交互に送った。対向は受信した207パケット（48 kHzで198,720サンプル）のうち38パケットで421 Hzを検出した。CoreS3は20 msの入力を211回送信し、48 kHzの下りを323,520サンプル再生経路に渡した。LCDの口開度は0～0.2、再生基準レベルの最大は358だった。

ドロワーからミュートと解除を1回ずつ行い、対応するイベントIDのACKを確認した。終了時はordered SCTPの `session.close` / `session.closed` でアイドルに戻った。6領域のハッシュと元の会話MOD `mod_b` 世代47の起動を復元確認した。再現手順は [Live WebRTC on CoreS3](../../components/live_peer/README.md) を参照。

`decisions/mod.cpp` から作成した MOD では、対向が発話 ID に対応する `happy` を返すと LCD に表情 3 が現れ、終了後に標準表情 0 に戻った。サーボは無効にして `gesture: none` を送った。うなずきの 2 段階の角度変更と元のトルク要求への復帰は PC の実 Wasm と模擬ドライバーで検証した。COM12 は 20 ms の入力を 200 回送り、48 kHz の返答を 329,280 サンプル再生経路に渡した。口の開度は 0～0.2、ピークは 358。ミュートと解除、HTTP 201、終了 ACK を確認した。

WakeNet 2.4.7 の「Hi, Stack Chan」モデルを含む標準ホストは 0x381d30 バイトで、既存の 4 MiB 領域に 516,816 バイトの空きがある。COM12 のローカル対向試験では、ドロワーで「ウェイクワード待機」を有効にし、16 kHz・512 サンプル単位で本体マイクを監視した。3 秒間の待機で接続が始まらないことを確認した後、Windows のスピーカーで Microsoft Zira の合言葉を再生した。1 回目に検出して双方向 Opus 会話に切り替わった。受け渡し後は 20 ms の入力を 176 回送り、48 kHz の下りを 330,240 サンプル再生経路に渡した。口開度 0～0.2、表情 3→0、ミュート・解除、終了 ACK を確認した。試験後は元の会話 MOD 世代 47 と 6 領域を照合した。この 1 回の測定から、騒音下での認識率は算出していない。

`provider-dialogues` の manifest が登録するのは `example-text-turn`。起動フックは持たず、`chatgpt` と `ai_stackchan_api` の経路で検証する。

### hand_props の PC 試験

`ctest --test-dir "$NATIVE_BUILD" -R hand-props --output-on-failure` は配布用の `.scmod` をビルドし、実ホストの MOD ローダーで起動する。顔の (20, 205) をタップし、押下時は表示を維持し、指を離すたびに次の小道具へ進むことを確認する。2周にわたり、一周後のマイク、次の本、終了後の表示解除、終了後に届くタップ、再起動時の初期表示を照合する。

画素比較を加える場合は、移植元 `c8fc50f1` の `firmware/` で `npm run test:hand-prop-render` を実行し、生成された `firmware/dist/hand-prop-render` の絶対パスを環境変数 `STACKCHAN_HAND_PROP_XS_FRAMES` に指定して同じ CTest を実行する。比較には原版の背景と各コマの表示時間を使う。部分描画と全画面再描画の両方で、全14種の計78状態が RGB565 で一致した。

### COM12 での ai_stackchan 検証

CoreS3 の実マイクから 16 kHz モノラルの音声を11,520、10,240サンプル取り込んだ。1往復目は `set_emotion` と `observe` を実行し、GC0308 の 176×144 JPEG（1,161バイト）を HTTPS 経由で検査した。2往復目は1往復目の質問と返答を受信側で照合した。Whisper・Responses・Speech の応答には LAN 上で決まった文と音を返す試験サーバーを使い、サーボは無効にした。

各返答は24 kHz・1秒の検査音で、2回合わせて48,000サンプルを渡し、I²S の48 kHz出力96,000フレームを計測した。アンダーランは0回。USBから顔画面の状態を照会しながら、再生と重なった描画は1往復目が8フレーム、12.53 FPS、最長102.744 ms、2往復目が9フレーム、13.94 FPS、最長102.498 msだった。口の開度は両回とも5回変化した。この MOD は原版に従って返答中の顔の自動モーションを休止する。Drawer の「会話を終了」後、端末の6領域と元の会話 MOD の起動を照合した。

### COM12 での media_player 検証

CoreS3 のタッチコンソールから入力し、AppBar を除いた 320×196 の RGB565 描画バッファで CRC32 を測った。参照値は同じ番組名・放送局名を表示した原版 XS/Piu の値。両言語ともアプリ一覧から起動し、放送局・エピソードの各一覧で次ページ、前ページ、プレイヤー画面への戻り、AppBar から顔への戻りを確認した。

| 言語 | 項目 | ラジオ | 放送局一覧 | Podcast | エピソード一覧 |
| --- | --- | --- | --- | --- | --- |
| 日本語 | XS 期待値 | 8412fda0 | 6a237c44 | 3180332d | 687a41a5 |
| 日本語 | COM12 実測 | 8412fda0 | 6a237c44 | 3180332d | 687a41a5 |
| 英語 | XS 期待値 | c6238b50 | a92670a3 | 777a7948 | 43950e35 |
| 英語 | COM12 実測 | c6238b50 | a92670a3 | 777a7948 | 43950e35 |

LAN 内の HTTP サーバーから 44.1 kHz・128 kbps の MP3 を実時間配信し、再生終了時にスピーカー出力を計測した。ピークは PCM の絶対値、アンダーランはホストが検出したバッファ枯渇回数。

| 終了した再生 | 出力サンプル数（48 kHz） | ピーク | アンダーラン |
| --- | ---: | ---: | ---: |
| 消音設定のラジオ | 71,472 | 0 | 0 |
| 再生中に音量を 0→100% に変えたラジオから Podcast へ交代 | 304,693 | 1,269 | 0 |
| Podcast からラジオの第2局へ交代 | 171,782 | 1,268 | 0 |
| ラジオを停止 | 82,756 | 1,268 | 0 |

試験後に factory、mod_a、mod_b、NVS、phy_init、voice_dict の全6領域の MD5 が試験前の値に一致し、元の会話 MOD（mod_b、世代47）が起動した。

同じ COM12 で `media_player` の Podcast 画像を検証した。LAN の試験サーバーが RSS を相対 URL へ 302 転送し、第1話の画像には 404 を返した。MiniApp は転送後の RSS を基準に番組画像を取得し、そこからの 302 を経て 320×160 の赤い JPEG を表示した。64×64 の表示枠の中心 (40,84) は RGB565 の `f800`、上端側 (40,55) と下端側 (40,110) は `0000` だった。

第2話の赤い JPEG の先頭16バイトを送ったところで応答を保留し、画面から第3話を選んで旧応答を再開した。第3話の青い画像は中心が `001f` となり、上端側の `0000` を確認した後も中心は `001f` を保った。AppBar から顔へ戻る操作を確認した。外部番組や公開 HTTPS 配信元はこの試験に含めていない。[Podcast 画像の実機試験](../../tests/hil/podcast_artwork_cores3.py)

### 顔の「押して話す」ボタン

COM12 の CoreS3 で、サーボ無効のホストとボタン試験用 MOD を使い、USB からタッチを入力した。(88,168) を原点とする 144×40 の LCD 転送領域を検査した。RGB565 の CRC32 は通常時が `2371fd37`、押下時が `431a5f2d` で、いずれも原版の XS/Piu キャプチャと一致した。白文字の画素 (141,182) を確認した。枠外へ移動している間は押下色と MOD の happy 表情が続き、枠外で指を離すと通常色と neutral 表情に戻った。背景をタップしても状態を保った。この試験は録音や音声プロバイダーを起動しない。[顔の PTT ボタンの実機試験](../../tests/hil/face_button_cores3.py)
