# C++ MOD API リファレンス（ESP-IDF / ABI v1）

[English](./api.md)

ESP-IDF C++ ホストでは、外部 MOD を独立した WebAssembly（`wasm32`）モジュールとしてビルドし、`.scmod` パッケージとして実行します。手順とレシピは [MOD 実装ガイド](./implementation-guide_ja.md) および [CoreS3 C++ MOD SDK](../../../../sdk/README.md) を参照してください。

## 実行モデルと ABI 境界

C++ MOD は `--target=wasm32 -mcpu=mvp`・`-nostdlib -ffreestanding -fno-exceptions -fno-rtti` で単一の WebAssembly 1 モジュールにコンパイルされます。ホストとのやり取りはインポート関数 `stackchan::call`（`stackchan_call(op, bytes, size)`）の 1 本のみで行い、`STACKCHAN_MOD` マクロが以下の 2 つの C シンボルをエクスポートします。

- `stackchan_abi_version()`：`1`（ABI v1）を返す
- `stackchan_event(uint32_t event)`：ホストイベントを `stackchan::Mod` の各コールバックへ振り分ける

[`mod_loader.cpp`](../../components/mod_loader/mod_loader.cpp) と [`mod.py`](../../tools/mod.py) が強制するリソース上限は次のとおりです。

| リソース | 上限 |
| --- | --- |
| `.scmod` スロット容量（`mod_a` / `mod_b`） | 512 KiB（20 バイトの `SCM1` ヘッダ含む） |
| Wasm リニアメモリ | 512 KiB（`--max-memory=524288`） |
| Wasm テーブル要素数 | 256 |
| イベント 1 回あたりのガス上限 | 2,000,000 ユニット |
| 既定の C++ 標準 | C++17（`SceneBuilder` 使用時は `--std c++20`） |

> [!NOTE]
> TypeDoc（`npm run generate-apidoc`）は Moddable TypeScript 版専用であり、C++ 版では非対応です。C++ MOD の一次仕様は [`firmware/sdk/core/include/stackchan/`](../../../../sdk/core/include/stackchan/mod.hpp)、[`firmware/sdk/providers/include/stackchan/`](../../../../sdk/providers/include/stackchan/koe.hpp)、[`firmware/abi/include/stackchan/`](../../../../abi/include/stackchan/mod_abi.h) の公開ヘッダを参照してください。

## エントリポイントとイベントコールバック（`stackchan::Mod`）

`stackchan::Mod` 構造体を定義し、[`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp) の `STACKCHAN_MOD(...)` で登録します。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.showBalloon("Hello, Stack-chan!");
}

constexpr Mod mod{nullptr, setup};
} // namespace
STACKCHAN_MOD(mod)
```

各コールバックは省略可能（`nullptr` は `SC_OK` 扱い）です。イベント処理が `SC_OK` 以外を返すと、ホストは MOD を停止して確保済みリソースを解放します。

| コールバック | 呼び出し契機 |
| --- | --- |
| `onLaunch()` | `StackchanContext` 有効化前の初期化（ここでは Dynamixel 登録のみ許可） |
| `onContextCreated(ctx)` | 起動時に 1 回実行。UI・入力・タイマーなどの初期設定を行う |
| `onTouchEnded(ctx)` | 顔画面 LCD のタップ（ステータスバー・ドロワー・顔ボタンに消費されなかった離上。`(x, y)` 座標なし） |
| `onClose(ctx)` | MOD 終了時または `ctx.lifecycle.close()` 要求後 |
| `onDrawerAction(ctx, actionId)` | ドロワーのボタンまたはトグルのタップ |
| `onDrawerSelection(ctx, actionId, value)` | `SC_DRAWER_CHOICE` / `SC_DRAWER_SWATCH` の選択肢変更 |
| `onTimer(ctx)` | `ctx.lifecycle.schedule(delayMs)` で予約した単発タイマーの発火 |
| `onMiniAppCreate(ctx, handle)` / `onMiniAppDispose(ctx, handle)` | ランチャーからのミニアプリ起動 / 終了 |
| `onMiniAppTouchBegin(ctx, x, y)` / `onMiniAppTouch(ctx, x, y)` | 320×196 ミニアプリ領域内の LCD 押下 / 離上（座標付き） |
| `onMiniAppFrame(ctx, handle)` | `ctx.ui.miniApps.scheduleFrame(handle, delayMs)` の発火 |
| `onFaceButton(ctx, token, pressed)` | `ctx.ui.addFaceButton` で顔画面上に配置したボタンの押下・離上（CoreS3 でのボタン A 代替） |
| `onSpeechEnded(ctx, ended)` | `AudioLease::startSay` / `playSfx` の完了通知（`completed` / `cancelled` / `failed`） |
| `onSceneEvent(ctx, event)` | `Scene::start` からのマーカー・効果音・完了・置換通知 |

物理入力（`ctx.input`）、ローカルピア受信（`ctx.connectivity.localPeer`）、`MainScreen` ウィジェットの操作は、`stackchan::dispatch` が登録済みリスナーへ自動的に配送します。

## `StackchanContext` と SDK ヘッダ構成

[`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp) の `StackchanContext` は 12 個の機能メンバ（および `ui` へのショートカット `showBalloon` / `hideBalloon`）を公開します。

| メンバ | 主な機能 |
| --- | --- |
| `ctx.ui` | 吹き出し（`showBalloon`, `showBalloonLines`, `hideBalloon`）、ドロワー、顔ボタン（`addFaceButton`）、`setMain`/`showFace`、`miniApps`、`setFace`/`registerFace`、`setHandAnimation`、`playHandProp`、`addEffect`、`setFaceMotions`、フレーム計測（`beginFrameWindow`, `endFrameWindow`, `renderedFrames`） |
| `ctx.face` | `setEmotion`, `setColor`, `setEyeOpen`, `setMouthOpen`, `setGaze` |
| `ctx.motion` | `getPose`, `setPose`, `setTorque`, `beginPoseSensing`, `lookAt`, `lookAway` |
| `ctx.audio` | `say`, `acquire(AudioChannel)`（`AudioLease`）、`microphone`, `speaker` |
| `ctx.conversation` | `say`, `remoteSession`（`activate`, `deactivate`, `requestStart`, `requestStop`, `status`） |
| `ctx.input` | 物理 `button`（CoreS3 は `power` のみ。`a`/`b`/`c` 非対応）、頭部静電容量 `touchPanel`（LCD とは別）、`imu`（[`inputs.hpp`](../../../../sdk/core/include/stackchan/inputs.hpp)） |
| `ctx.lighting` | `led.head` / `led["head"]`、`lightOn`, `lightOff`, `lightBlink`, `lightRainbow` |
| `ctx.camera` | `available`, `start`, `capture`, `Frame::read`, `Frame::close`, `stop` |
| `ctx.power` | `readBatteryLevel` |
| `ctx.connectivity` | `network`, `wait`, `http`（primary / secondary）、`localPeer`, `dnssd`, `beacon` |
| `ctx.i18n` | `useCatalog`, `locale`, `setLocalizationLanguage`, `localize`（[`i18n.hpp`](../../../../sdk/core/include/stackchan/i18n.hpp)） |
| `ctx.lifecycle` | `epochMilliseconds`, `schedule`, `cancelTimer`, `close` |

さらに、`firmware/sdk/core/include/stackchan/` および `firmware/sdk/providers/include/stackchan/` の個別ヘッダを追加インクルードして機能を利用できます。

- **シーンと一時モーション**：[`scene.hpp`](../../../../sdk/core/include/stackchan/scene.hpp)（C++20 `SceneBuilder<Mask>`・`Scene::start`、C++17 `scene::play`/`animate`/`poll`/`stop`）、[`temporary_motion.hpp`](../../../../sdk/core/include/stackchan/temporary_motion.hpp)
- **サーバー・通信**：[`http_server.hpp`](../../../../sdk/core/include/stackchan/http_server.hpp)（`web::HttpServerService`）、[`websocket.hpp`](../../../../sdk/core/include/stackchan/websocket.hpp)、[`mcp_server.hpp`](../../../../sdk/providers/include/stackchan/mcp_server.hpp)
- **音声・会話・メディア**：[`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp)（`StackchanVoice`, `speakJapanese`）、[`cascaded_conversation.hpp`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp)、[`live.hpp`](../../../../sdk/core/include/stackchan/live.hpp)、[`media.hpp`](../../../../sdk/core/include/stackchan/media.hpp)、[`wakeword.hpp`](../../../../sdk/core/include/stackchan/wakeword.hpp)
- **設定・周辺機器**：[`preferences.hpp`](../../../../sdk/core/include/stackchan/preferences.hpp)、[`sd_mods.hpp`](../../../../sdk/core/include/stackchan/sd_mods.hpp)、[`rfid.hpp`](../../../../sdk/core/include/stackchan/rfid.hpp)、[`stk_ble.hpp`](../../../../sdk/core/include/stackchan/stk_ble.hpp)、[`dynamixel.hpp`](../../../../sdk/providers/include/stackchan/dynamixel.hpp)、[`rs30x.hpp`](../../../../sdk/providers/include/stackchan/rs30x.hpp)

### 文字列の受け渡し（`stackchan::Text`）

`ctx.showBalloon`、`ctx.audio.say`、`ctx.ui.setFace` など UTF-8 文字列を受け取る API は、[`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp) の非所有ビュー `stackchan::Text`（`{const char* data, uint32_t size}`）を使用します。

- **文字列リテラルと可変長バッファの違い**：文字列リテラル（`const char (&)[N]`、例：`"Hello"`）は暗黙に `Text` へ変換され、`size = N - 1`（終端 NUL `'\0'` を除外）になります。一方、`char*` / `const char*` からの暗黙変換はないため、`ctx.showBalloon(ptr)` のように渡すとコンパイルエラーになります。また、固定長バッファ `char buf[N]` をそのまま渡しても、書き込んだ長さではなく配列長全体 `N - 1` が `size` に推論されます。
- **`Text{pointer, byteLength}` で明示指定**：実行時に組み立てたバッファや `char*` を渡すときは、`Text{pointer, byteLength}` で先頭ポインタと**終端 NUL（`'\0'`）を除いた使用済みバイト数**を明示します。
- **寿命（ライフタイム）**：`Text` は文字列をコピー・所有しません。`showBalloon` や `say` のような同期 API は呼び出し中にホスト側へバイト列をコピーするため、関数内のローカルバッファをそのまま渡せます。コールバックをまたいで `Text` を保持する場合（カタログ登録など）は、参照先バッファの寿命を `Text` より長く保ってください。同様に、`onDrawerSelection` に渡される `Text` はコールバック中のみ、`i18n.localize` の戻り値は指定した `MessageBuffer<N>` が生存・未上書きの間のみ有効です。

```cpp
Status showCount(StackchanContext& ctx, uint32_t count) {
    char buf[32] = "Count: ";
    char digits[10];
    uint32_t used = 7;
    uint32_t n = 0;
    do {
        digits[n++] = static_cast<char>('0' + (count % 10));
        count /= 10;
    } while (count != 0);
    while (n > 0) {
        buf[used++] = digits[--n];
    }
    // char* p = buf;
    // ctx.showBalloon(p);                    // コンパイルエラー: char* -> Text の暗黙変換はない
    // ctx.showBalloon(buf);                  // 誤り: size が使用済み長ではなく sizeof(buf) - 1 (31) になる
    return ctx.showBalloon(Text{buf, used});  // 書き込んだバイト数のみ渡す（終端 NUL 除外）
}
```

### Moddable JS 版との主な差異・非対応事項

- **`context.log` は未提供**：Wasm MOD 向けの汎用ログ出力 API はありません。ユーザー向け状態表示には `ctx.ui.showBalloon(...)` を使い、起動・異常終了の記録（`mod-boot:*` など）は USB Serial/JTAG で確認します。
- **`audio.sing()` および `setSpeechPlayback()` は未提供**：歌唱記法の直接再生やプレイヤー差し替え API は `ctx.audio` にありません。音声記号列の合成には [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp)（`StackchanVoice::setKoe` / `say`）を、独自プロバイダによる再生には `ctx.audio.speaker` への直接書き込みを利用してください。
- **Promise や `using` 構文は非対応**：イベントはすべて同期コールバックです。継続的な処理は `ctx.lifecycle.schedule(ms)` と `onTimer` によるステートマシンとして記述します。

## サブシステム詳細

### 座標系とモーション

![スタックチャンの座標系](../../../moddable/docs/images/coordinate.jpg)

モーションおよび視線計算（[`gaze.c`](../../../../core/motion/gaze.c)）は**右手系**を採用し、`sc_point`（`{x, y, z}`）は**メートル**、`sc_pose`（`{yaw, pitch, roll, seconds}`）は**ラジアン**で表します。

- `+X` 軸：顔の前方（`+roll` はスタックチャンから見て時計回りの傾き）
- `+Y` 軸：顔の左側（`+pitch` は下向き）
- `+Z` 軸：頭の上方（`+yaw` は左向き）

目と首を連動させて対象を見る場合は `ctx.motion.lookAt({x, y, z})` と `lookAway()` を使います。単発の首動作でトルクを保持したままにしない場合は、[`temporary_motion.hpp`](../../../../sdk/core/include/stackchan/temporary_motion.hpp) の `temporary_motion::begin()` / `setPose(...)` / `end()` で囲みます。`Scene` が首リソース（`SC_RES_NECK`）を専有している間、直接モーション操作は `SC_BUSY` を返します。

### UI・吹き出し・ドロワー・ミニアプリ

- **吹き出し**（[`balloon_abi.h`](../../../../abi/include/stackchan/balloon_abi.h)）：最大 `SC_BALLOON_MAX_TEXT`（1,024 バイト UTF-8）、明示行は最大 `SC_BALLOON_MAX_ROWS`（8 行）。`ShowBalloonOptions::tail` は `automatic` / `topLeft` / `topRight` / `bottomLeft` / `bottomRight` を指定でき、`automatic` では `top` 指定時に `bottomLeft`、未指定時に `topLeft` が選ばれます。
- **ドロワー**（[`drawer_abi.h`](../../../../abi/include/stackchan/drawer_abi.h)）：最大 16 項目。`setDrawerButtons`、`addDrawerButton`、`addDrawerItem`（トグル `SC_DRAWER_TOGGLE`、選択肢 `SC_DRAWER_CHOICE`、色見本 `SC_DRAWER_SWATCH`、各最大 32 選択肢）に対応します。
- **メイン画面とミニアプリ**（[`main_screen.hpp`](../../../../sdk/core/include/stackchan/main_screen.hpp)）：`ctx.ui.miniApps.registerApp` で最大 8 本のミニアプリを登録できます。描画手段はテキスト表示（`setView`）、コマンド上限 128・スプライト 16 スロットの `MiniAppCanvas`、最大 16 ノードのウィジェット画面（`openWidgets` / `setMain`）と3D描画の MainScene3D です。詳細は [ミニアプリ](./mini-apps_ja.md) を参照してください。
- **ローカライズ**：`ctx.i18n.useCatalog(...)` と呼び出し側バッファ `MessageBuffer<N>` を用いて `ctx.i18n.localize(...)` を呼びます。詳細は [ファームウェアのローカライズ](./localization_ja.md) を参照してください。
- **3D 描画**：[MainScene3D と子Wasmの3D描画API](scene3d_ja.md)。2DのMainCanvasと同じ画面・タイマー・presentを使います。

### 音声と会話パイプライン

- **チャネルリース（`AudioLease`）**：`ctx.audio.acquire(AudioChannel::speech | media | sfx)` で排他管理されたチャネルを取得します。`startSay(text)`（最大 `SC_AUDIO_SAY_MAX_BYTES`）と `playSfx({hz, ms})` は操作 ID を返し、完了時に `onSpeechEnded` が呼ばれます。`startMedia(budget)` は `media::MediaPlayer` 用の再生準備を行います。
- **生 PCM（`Microphone` / `Speaker`）**：`speaker.runtime.acquire(budget)`（バッファ上限 `SC_AUDIO_MAX_BUFFER_BYTES` = 128 KiB）後にモノラル 16-bit signed PCM（`MonoPcm<N>` または `writePacked`、8,000〜48,000 Hz、1 回最大 24,000 バイト）を入出力し、終了時に `drainPlayback()` または `abortPlayback()` と `release()` を呼びます。
- **音声会話**：`CascadedConversation`（[`cascaded_conversation.hpp`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp)）で再生を最後まで流す場合は `readReply` が `0` を返すまで読み切ってから `close({CloseOptions::Mode::drain})` を呼びます（`timeoutMs` に 0 以外を指定すると `SC_INVALID`）。WebRTC による Live 会話は [`live.hpp`](../../../../sdk/core/include/stackchan/live.hpp) を使います。

### 入力とタッチの使い分け（LCD タップ・顔ボタン・ミニアプリ・物理入力）

前面 LCD のタッチ操作と、外部の物理ボタン・頭部センサーは別々の API です。用途に応じて次を使い分けてください。

| 入力対象 | API / コールバック | CoreS3 での対応状況と動作 |
| --- | --- | --- |
| 顔画面 LCD のタップ | `Mod::onTouchEnded(ctx)` | **CoreS3 で常時利用可能**。320×240 の顔画面でステータスバー・ドロワー・顔ボタンに消費されなかったタップ離上で発火。`(x, y)` 座標は渡されません。 |
| 顔画面上のボタン（顔ボタン） | `ctx.ui.addFaceButton(sc_face_button)` + `Mod::onFaceButton(ctx, token, pressed)`（[`face_button_abi.h`](../../../../abi/include/stackchan/face_button_abi.h)） | CoreS3 で利用可能（**同時登録は 1 個まで**。使用中に `addFaceButton` を呼ぶと `removeFaceButton` で解除するまで `SC_BUSY` を返します）。顔画面に押下/離上付きの画面ボタンを配置します。物理ボタン A 非対応時の代替に推奨。 |
| ミニアプリ / `MainScreen` の LCD タッチ | `Mod::onMiniAppTouchBegin` / `onMiniAppTouch(ctx, x, y)` または `MainScreen` ウィジェットコールバック | **ミニアプリ（320×196）または `MainScreen` 表示中に利用可能**。`(x, y)` 座標やウィジェット操作（`onTap` / `onSlide` / `onScroll`）を受け取ります。 |
| ドロワーメニューのタップ | `ctx.ui.addDrawerButton` / `addDrawerItem` + `Mod::onDrawerAction` / `onDrawerSelection` | **CoreS3 で常時利用可能**。顔画面を覆わずに操作メニューや設定を追加したいときに使います。 |
| 物理ボタン（`ctx.input.button.*`） | `ctx.input.button.power`（ABI 上は `a`, `b`, `c` も定義） | [`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) が CoreS3 で提供するのは **`power` のみ**。`button.a` / `b` / `c` は `available()` が `false` となり、`onEvent(...)` は `SC_UNAVAILABLE` を返します。 |
| 頭部タッチパネル（`ctx.input.touchPanel`） | `available()` → `start()` → `subscribe()` / `onEvent()` | **頭部の静電容量センサー（任意装備・前面 LCD とは別）**。`SC_PRESS`・`SC_RELEASE`（`has_tap` 付き）・`SC_FORWARD_SWIPE`・`SC_BACKWARD_SWIPE` を通知します。 |
| IMU（`ctx.input.imu`） | `available()` → `start()` → `onEvent()` | 任意センサー。`SC_SHAKE`・`SC_FALLEN_*`・`SC_UPSIDE_DOWN` を通知します。 |

> [!IMPORTANT]
> `ctx.input.button.*`・`touchPanel`・`imu` は必ず先に `available()` を確認してください。CoreS3 では `ctx.input.button.a`（および `b` / `c`）が存在しないため、`onContextCreated` でこれらを必須扱いにして `SC_UNAVAILABLE` を返すと MOD が起動失敗（A/B スロット退避または USB リカバリ）になります。ボタン A の代替には `ctx.ui.addFaceButton` + `onFaceButton`（または `onTouchEnded`）を使ってください。

### 通信とカメラ

- **ネットワークと HTTP**：`ctx.connectivity.network()` で状態確認、`ctx.connectivity.wait(timeoutMs)` で待機します（`connecting` / `connected` / `skipped` / `failed`）。`ctx.connectivity.http` は `primary` / `secondary` の 2 チャネルを持ち、呼び出し側が確保した `Request<N>` / `Chunk<N>` バッファで通信します。
- **近距離通信と HTTP サーバー**：ESP-NOW / BLE Serial の近距離通信は `ctx.connectivity.localPeer`（[ローカルピア通信](./local-peer-communication_ja.md)）、LAN 向け HTTP サーバーは `web::HttpServerService<Routes, Capacity>` を使用します。
- **カメラ**：`ctx.camera.available()` で対応有無を確認してから `start()` を呼びます。フレームごとに `frame.close()`、撮影終了時に `ctx.camera.stop()` を必ず実行してください。

## エラー処理・所有権・ライフサイクル

失敗し得る操作はすべて `Result<T, E>`（`Status = Result<Unit, sc_status>`）を返します。`isOk()` / `isErr()` で分岐するか、`.andThen(...)` / `.map(...)` / `.match(...)` で連結してください。

| ステータス（`sc_status`） | 意味 |
| --- | --- |
| `SC_OK`（`0`） | 成功 |
| `SC_INVALID`（`-1`） | 引数不正、不正な UTF-8、範囲外オプション、状態不一致 |
| `SC_UNAVAILABLE`（`-2`） | 対象ハードウェア・機能が未搭載または未初期化 |
| `SC_BUSY`（`-3`） | 別の処理がデバイスやチャネルを専有中 |
| `SC_IO`（`-4`） | ハードウェア・通信・ストレージの入出力失敗 |
| `SC_LIMIT`（`-5`） | バッファ長・登録枠（ドロワー/ウィジェット/ミニアプリ）・メモリ上限超過 |

ローカルピア API は `sc_status` ではなく `SC_PEER_*` を返す `PeerResult<T>` を使用します。

MOD 内で複数リソースを確実に逆順解放するには、`ModScope<Capacity>` と `withResourceScope` を使います。

```cpp
ModScope<4> scope;
Status result = withResourceScope(scope, [&](ModScope<4>& s) {
    return s.acquire(session, [&] { return openSession(ctx); });
});
```

処理がエラーを返すと `withResourceScope` が `scope.close()` を呼び出し、それ以前に確保したリソースを逆順に解放します。また、MOD の終了・クローズ・イベント異常終了時には、ホスト側の `InstalledMod::release` がタイマー・HTTP・BLE・ローカルピア・カメラ・音声・サーボ・LED・UI を自動でクリーンアップします。起動時（`onLaunch` / `onContextCreated`）に失敗した場合は当該スロットが拒否され、もう一方の A/B スロットへ戻るか USB リカバリの吹き出しを表示します。

## 確認方法

ESP-IDF を使わず、SDK だけで任意の `.cpp` ファイル（複数指定可）から MOD をコンパイルできます。

```sh
# 任意の場所にある自作 MOD をビルド
python3 ports/esp_idf/tools/mod.py build path/to/my_mod.cpp -o my_mod.scmod

# 付属の最小サンプルをビルド
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod
```

実機（CoreS3）へ導入して ABI 読み込みと起動を確認するには次を実行します。

```sh
python3 ports/esp_idf/tools/mod.py install my_mod.scmod --port PORT
```

成功すると、シリアル出力の `mod-boot: ready slot=mod_a|mod_b generation=N` を検証したうえで `Booted mod_a, generation N.`（または `mod_b`）と表示されます。
