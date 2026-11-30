# CoreS3 への移植と検証

比較対象は `feat/mod-hand-prop-gestures` の `c8fc50f1`。独立配布する C++ MOD をホストにインストールし、元の MOD が行う操作を再現できることを完了条件とする。ボードや外部プロバイダの違いで検証条件が変わる場合は機能ごとに記録する。

| 領域 | 確認した範囲 | 残る作業 |
|---|---|---|
| ホストと MOD | ESP-IDF ホスト、独立インストール、起動・終了と資源解放、描画と通信の分離 | 既存 MOD を移す過程で公開 I/F とイベントを照合 |
| 顔・手・小物・エフェクト | COM12 で標準顔の表情8種、手3種、小物14種、エモーティコン12種、重ね合わせと全消去を照合。組み込み顔デザイン8種、画像アバターの4表情、左右別の視線、サッカード、元の顔への復帰も LCD 転送画素で確認。[表現ギャラリー](../packages/expression_gallery/README.md)・[顔ギャラリー](../packages/face_gallery/README.md) | MOD 独自の画像パック登録、Avatar DSL で定義する顔 |
| 吹き出しと画面 | AppBar、DrawerMenu、MiniApp の登録・起動・終了、ゲーム画面の描画とタッチ | 吹き出しの表示・更新・消去、複数行・配置、独自画面のライフサイクル、ローカライズ |
| 音声・会話 | 日本語のマイク入力、STT・LLM・TTS、複数ターン、HTTPS ストリーミング再生 | 元の音声プロバイダと MOD、リアルタイム会話、USB オーディオ、ウェイクワード、共有メディアの動作差分 |
| 入出力 | LCD タッチ、M5 ベースの頭部 LED と首の姿勢・トルクを扱うコード | カメラ、ボタン・トップパネル・IMU、LED アニメーション、電源、設定、サーボ・ベース別の対応 |
| 通信 | Wi-Fi STA・再接続、HTTP/HTTPS クライアント | ピア間通信、BLE、HTTP サーバー、MCP、設定サービス |
| アプリ | 会話 MOD、JUMP、手・小物などの個別パッケージ | 移植元の `firmware/mods/examples` と照合して残る利用例を移植し、必要な機器・サービスで検証 |

会話の測定条件は [CascadedConversation 試験](cascaded-conversation-cores3.md)、画面遷移は [AppBar 試験](appbar-cores3.md)、ゲーム中の衝突・再スタート・顔画面への復帰は [JUMP の操作試験](../packages/stackchan_jump/README.md)に記録している。
