# CoreS3 C++ MOD SDK

展開先で Python 3.10 以降、wasm32 対応の clang++ と同じバージョンの wasm-ld を使います。Ubuntu では clang と lld をインストールします。ビルドにESP-IDFは不要です。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod
```

標準はC++17です。SceneBuilder を使う場合は `--std c++20` を指定します。公開ヘッダーは `sdk/core/include/stackchan` にあります。

## Host の起動画面を使う

同じ配布物の Host で `stackchan/boot_wifi.hpp` を読み込み、`Mod` の先頭に `useHostStartup` を指定します。

```cpp
#include "stackchan/boot_wifi.hpp"
using namespace stackchan;

Status start(StackchanContext& ctx) {
    auto offline = startupOffline();
    if (offline.isErr())
        return Status::err(offline.error());
    return ctx.showBalloon(offline.value() ? Text{"Offline"} : Text{"Ready"});
}
constexpr Mod mod{useHostStartup, start};
STACKCHAN_MOD(mod)
```

Host が設定、SD 管理、Wi-Fi 接続、時刻同期を終えてから `start` を呼びます。
オフライン選択時や未設定時は `startupOffline()` が true を返します。MOD は再接続や登録を自動で開始せず、ユーザーの操作を待ちます。
電源ボタンで MOD を終了して SD 管理を開き、戻ると MOD を再作成します。終了処理で通信と音声を解放してください。
独自の起動処理を使う MOD は従来どおり `onLaunch` を指定できます。古い Host は起動画面の要求に `SC_UNAVAILABLE` を返します。

## 完全な URI を QR で表示する

`stackchan/qr.hpp` の `showQr` は専用の MainScreen に表示します。
`QrPayload{completeUri}` にはクエリを含む完全な URI を渡します。
手入力用の短い URI やコードは別に保持し、コードを画面下のラベルに描きます。

```cpp
MainCanvas<16> frame{};
frame.canvas.clear(1, 0xffff);
frame.canvas.label(126, 180, "ABCD-EFGH", 0);
auto status = showQr(screen, QrPayload{completeUri}, frame);
```

UTF-8 で 1〜320 バイト、既定の表示枠は 176×176 ピクセルです。160×160 未満の枠、画面外への配置、描画コマンドの空きが5件未満の場合は失敗します。失敗時は古い QR を消して `QR unavailable` を表示します。イベントからエラーをそのまま返すと MOD が終了するので、再発行などの処理を決めて `Status::ok({})` を返してください。

Host は QR ごとに 64×64 の RGB565 タイルを4枚生成し、キャンバスのスプライト領域 32 KiB をすべて使います。作業用タイルは約 8 KiB です。更新中は描画中の旧フレームも一時的に残るため、内容が変わったときだけ呼び出し、使い終えた画面は閉じます。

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

### WebRTC signaling callbacks

Build the host with `STACKCHAN_ENABLE_WEBRTC=ON`. Rebuild MODs that used the former broker operation with this SDK. Operation 477 is retired. Existing direct Live calls still use `live::open`.

Keep a `stackchan::live::PeerSession<Adapter>` and its adapter in MOD storage. Call `session.open(options, adapter)`, then `session.poll(ctx)` on each tick while the host connects. The SDK invokes the adapter in the MOD.

- `bool createSession(StackchanContext&, Text offer)` starts signaling. The SDK retains the offer until cleanup.
- `int poll(StackchanContext&, sc_live_answer&)` returns 0 while pending, 1 with the answer, or a negative value on failure. Supply a NUL-terminated SDP of up to 16384 bytes and a session ID of up to 256 bytes. The built-in Live event handler requires that ID to match the start event.
- `bool hangup(StackchanContext&, Text sessionId)` releases signaling resources, including an unfinished request when the ID is empty. Call `session.close(ctx)` to stop locally or `session.finish(ctx)` after remote termination. The SDK reserves the single live channel until close or finish runs hangup. Do not mix raw ABI calls with PeerSession or dispatch work from a previous call after finish. If the MOD traps or is unloaded, the host releases local resources but cannot run guest cleanup. Configure server-side expiry for abandoned sessions.

Set `options.raw_channel = 1` for a MOD-defined protocol on `oai-events`. Use `2` for runtime peers on `events`. Older hosts reject mode 2 with `SC_INVALID`. With two `events` streams, the first to deliver text or binary JSON becomes the reply stream. In this mode `output.interrupted` discards queued audio. An external peer's pending subscription events remain readable after exit until drained, another session opens or the MOD unloads. Use `live::send` and `live::receive` for text frames and `live::ready(initiallyMuted)` after the handshake. Each queue holds eight frames of up to 4096 bytes each. Retry on `SC_LIMIT` when the channel is opening, the send queue is full, or no frame is available. Drain incoming messages regularly. A receive overflow ends the call.
