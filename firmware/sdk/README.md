# CoreS3 C++ MOD SDK

展開先で Python 3.10 以降、wasm32 対応の clang++ と同じバージョンの wasm-ld を使います。Ubuntu では clang と lld をインストールします。ビルドにESP-IDFは不要です。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod
```

標準はC++17です。SceneBuilder を使う場合は `--std c++20` を指定します。公開ヘッダーは `sdk/core/include/stackchan` にあります。

## 実機への導入

ESP-IDF 6.1 の Python 環境（esptool と pyserial）で、同じ配布物に含まれるホストZIPを展開せずに使います。次のコマンドは機器に書き込み、再起動します。PORT は接続先に置き換えてください。

- 空の機体の初期設定には `python3 ports/esp_idf/tools/firmware.py setup cores3-host.zip --port PORT` を使います。初期MODと辞書も書き込みます。
- 同じパーティション構成のC++ホストの更新には `python3 ports/esp_idf/tools/firmware.py update cores3-host.zip --port PORT` を使います。アプリ領域だけを更新します。
- MODの入れ替えには `python3 ports/esp_idf/tools/mod.py install hello.scmod --port PORT` を使います。

書き込みと並行してSDカードからMODを切り替えないでください。スロットの変更を検出して停止した場合は、本体を再起動してください。初期MODの設定画面ではBLE経由の設定書き込みを自動で開始しません。

Moddable 版からの直接更新は対象外です。パーティションが異なる場合は操作を中止してください。

## 会話の終了

CascadedConversation の再生を最後まで流す場合は `readReply` が0を返すまでPCMを読み、`close({CloseOptions::Mode::drain})` を呼びます。読み取り中は `SC_BUSY` が返り、読み取りを継続できます。同期ドライバーは時間制限を保証できないため、`timeoutMs` に0以外を指定すると `SC_INVALID` を返します。

## C++ MODのサンプル

SDKの展開先で、使いたいディレクトリの `mod.cpp` を1つ指定します。リポジトリでは `firmware` が起点です。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
```

`hello_balloon` はC++17用の入門例です。以下はModdable版の17種類を基準に整理したC++20用の例です。MODをインストールすると現在のMODが切り替わるので、先に初期MODで接続設定を済ませてください。

| ディレクトリ | 操作・対応範囲 |
|---|---|
| ai_conversation | Drawerの「AI 会話」で「押して話す」か「Live WebRTC」を選択。変更は再起動後。前者は画面の「押して話す」ボタンで最長6秒（CoreS3ホストが提供する物理ボタンはpowerのみで物理ボタンAは非対応）、後者は「OpenAI 会話」で開始。Liveはホストの応答委任設定を使い、Decisionsで表情や手、道具を表示。自動うなずきは行いません。外部API利用料が発生し得ます |
| media_player | ミニアプリからPodcastとWeb Radioを選択。Podcastは指定したHTTPS配信先だけに接続し、画像の自動取得は行いません。転送先の変更で再生できない場合があります |
| stackchan_minigames | JumpとCatchを登録。UIサンプルとTouch Checkは未移植 |
| pose_sync | DrawerでStop、Leader、Followerを選択。初期状態はStop。Local Peerで首の角度を100msごとに送信。送信元の認証はないため、信頼できる端末だけの環境で使用。挨拶表示は未移植 |
| dock_bridge | USB Dockとの会話をDrawerまたは頭部の前後スワイプで開始・停止 |
| avatar-dsl / image_avatar_lite | 顔の定義と画像を使う例 |
| calibration / setup_rs30x | 首の校正とRS30xの動作確認。後者は物理ボタンAの入力で回転する実装だが、CoreS3ホストが提供する物理ボタンはpowerのみのため回転不可 |
| dynamixel | タップでID 1・2の位置取得とLED切替。自動運転や動作モード変更は行いません |
| m5stackchan_smoke | Drawerから首と頭部LEDの動作確認を開始 |
| mediapipe_ble / mcp | BLEは送信元を認証しないため、視線・表情・手だけを画面に反映し、首は動かしません。MCPは初期停止。Drawerの「MCP (HTTP)」で起動・停止します |
| rfid / unit_temperature | 対応する外付けユニットが必要 |

MCPは平文HTTPで認証トークンも暗号化されません。隔離した試験用ネットワークで専用の使い捨てトークンを使い、利用後は停止してください。

首を使う例は機体の原点・可動範囲を確認してから使ってください。姿勢同期やメディアの視線操作でも首が動くことがあります。

`dock_rtc` のHub経由のWebRTC接続と `muse_conversation` のペアリング・会話は、このSDKに対応する接続機能がないため未収録です。USBの `dock_bridge` とは接続方式が異なります。
