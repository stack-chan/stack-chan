# 次セッションの移植タスク

移植元は `feat/mod-hand-prop-gestures@c8fc50f1`、作業ブランチは `codex/stackchan-core-layout`。1行を1担当に割り当てる。実機は同時に1担当が使用し、会話・音響の比較と最終確認はCOM12で行う。異常系は退避した6領域と元の起動世代まで復元する。機能ごとのコミット、計測条件、実測値は[実機台帳](port-status.md)、42件の内訳は[example対応表](example-ports.md)に残す。

| 担当 | 現在地と完了条件 |
|---|---|
| 会話・描画性能 | COM12で変更前後各3回とDrawer開閉30回を測定済み。候補版の1回で21.571 msのアンダーラン、開閉後の最大連続領域は基準版より6,144 B小さい。各ホストで再現条件と音声・描画・RAMへの寄与を切り分け、修正後に同条件で再測定。[比較結果](port-status.md#一時ホットスポットでの統合比較) |
| BLEビーコン・音声 | COM12送信時に13,200サンプル投入・ミキサー出力0を観測。直近の診断実行は送信機の起動通知待ちでタイムアウトし、両機の6領域と元の起動世代を復元した。起動の再現条件を調べてから、広告と音声の成否を別に調べ、両方向のHello/Bye、再起動、重複抑止、COM12での可聴出力を確認。[試験コード](../../tests/hil/beacon_roundtrip_cores3.py) |
| 外部会話プロバイダー | [#842](https://github.com/stack-chan/stack-chan/pull/842) で7経路の実サービス試験手順を定義。[#849](https://github.com/stack-chan/stack-chan/pull/849) の試験ツールで通常版 minimal_voice WASM を既存ホスト ABI 経由で PC 上で動かし、OpenAI 実サービスと2往復した。各ターンで 24 kHz PCM の受信と再生バッファの排出を確認し、音声資源を解放した。minimal_voice の実機での出音・聴取と中断復帰、残る6経路（ai_stackchan、ai_stackchan_api、chatgpt、chat_audioio、openai_live_webrtc、voice_path_check）の実サービス試験は未完了。WebRTC 3経路の返答中FPS・最長間隔・音切れも測定する。 |
| 公開メディア | 実番組のRSS、リダイレクト、画像、エピソード再生と、外部WebRadioの継続受信・再接続を確認。 |
| Android Dock | Android実端末でUSB音声入出力、字幕、承認・中断・再開と音響を確認。Windows対向のプロトコル試験済み。 |
| 首・サーボ | COM12のpitch静止値608が指令下限636より小さい。個体の中立位置と安全な可動域を確定し、うなずき、見回し、mimic_follow、歓声、smokeで実角度・トルク解除を確認。外部PWM、SCServo、RS30X、DYNAMIXELは各対象機で実配線・校正保存を確認。 |
| 入力・LED | 頭部タッチ・スワイプ、向き・振動・タップ、物理A/B/C、頭部LEDの実発光を実操作で照合。照明の制御ACK・模擬ジェスチャー試験済み。 |
| 外部センサー・タグ | カメラ映像を使ったMediaPipe BLE、実物のUnitV2とSHT3x、RFID実タグの検出・着脱・読み書きを確認。 |
| SDK・画面の最終照合 | [#841](https://github.com/stack-chan/stack-chan/pull/841) で[42件のSDK契約索引](sdk-contracts.md)を追加し、[BLE設定受信のPC回帰試験](../../tests/installed_mod/preference_receiver.cpp)で同じ接続IDで再接続しても前回の受信断片を引き継がないことを確認。[#846](https://github.com/stack-chan/stack-chan/pull/846) では標準 MOD の実 WASM と PC 上の模擬 BLE で、設定画面の退出時に PreferenceServer がサービスを一度だけ解放し、再入場時に新たに取得することを確認。端末の実 BLE（無線・GATT）での終了・再起動と DYNAMIXEL の終了経路は未確認。対応表42件について公開I/F、所有資源、原版のレイアウト・状態色・操作差を照合。追加の顔定義と対象機の能力差は該当MODに記録。順序依存の解放やキャンセルは必要に応じESBMCで反例を確認。 |

完了済みの項目には、A/B起動・復旧、実SDからの導入・後片付け、3言語のlocalized_drawer、Drawer Timeline、顔・手・小物・エモーティコン、日本語吹き出し、k8x12、JUMPの操作試験がある。JUMPのピクセル照合は受け入れ条件から除外した。標準MODの起動Wi-Fiは `62a46ad8` で保存接続の失敗→Offline、一時2.4GHz接続のRetry→時刻同期→顔・DrawerまでCOM12で確認済み。
### COM12で完了した4件

単体PodcastはLANのRSS・画像・MP3を使い、顔に戻った後の継続再生、停止・切断・再生し直し、60.03秒の自然終了まで確認した。自然終了時は2,647,296サンプル投入、2,881,411フレーム出力、アンダーラン0回。Playgroundはトースト・押下色・ドラッグ取消・モーダル・Exit、hello_balloonは顔タップ前後の76画素一致、CATCHは3点・3ミス・中央タップ再開・顔復帰に合格した。ホストは `660b2906`。
