# C++ MOD 実装ガイド（ESP-IDF / ABI v1）

[English](./implementation-guide.md)

このガイドでは、ESP-IDF CoreS3 ホスト向けに C++ MOD を設計・ビルド・書き込み・検証するための基本原則とレシピをまとめます。型とステータス一覧は [C++ MOD API リファレンス](./api_ja.md) を参照してください。

## 1. 最小 MOD のビルド・導入・確認

### 最小の MOD（`hello_balloon`）

C++ MOD は [`stackchan/mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp)、`stackchan::Mod` コールバック構造体、`STACKCHAN_MOD(...)` の 3 点で構成されます（[`packages/examples/hello_balloon/mod.cpp`](../../../../packages/examples/hello_balloon/mod.cpp)）。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.showBalloon("Hello from a MOD!");
}

constexpr Mod mod{nullptr, setup};
} // namespace
STACKCHAN_MOD(mod)
```

### ビルドと実機への導入

MOD のビルドには Python 3.10 以降、wasm32 対応の `clang++`、同じバージョンの `wasm-ld` が必要です（ESP-IDF は不要）。`mod.py build` は**任意のパスにある `.cpp` ファイル**（複数指定可）を受け取り、SDK のインクルードパスを自動付与します。リポジトリの `firmware/`（または `mod-sdk.zip` の展開先）で実行します。

```sh
# 任意の場所にある自作 MOD をビルド（既定 C++17・複数 .cpp 指定可）
python3 ports/esp_idf/tools/mod.py build path/to/my_mod.cpp -o my_mod.scmod

# 付属の C++17 最小サンプル
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod

# C++20（SceneBuilder や C++20 サンプルを使う場合）
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
```

C++ ホスト導入済みの CoreS3 へ書き込むには、ESP-IDF 6.1 の Python 環境（`esptool` と `pyserial`）で次を実行します（空の機体へのホスト初回導入は [`firmware/sdk/README.md`](../../../../sdk/README.md) を参照）。

```sh
python3 ports/esp_idf/tools/mod.py install my_mod.scmod --port PORT
```

### 確認方法

- `mod.py install` は [`partitions.csv`](../../partitions.csv) の非アクティブ側スロット（`mod_a` または `mod_b`）へ世代番号を増やして書き込み、再起動後に USB Serial/JTAG の `mod-boot: ready slot=mod_a|mod_b generation=N` を確認します。
- 書き込みと並行して SD カード（`/sdcard/mods/*.scmod`）から MOD を切り替えないでください。スロット変更を検出して停止した場合は本体を再起動して再実行します。
- Moddable JS 版ホストへの直接導入はできません（パーティション構成・バイナリ形式が非互換です）。

## 2. C++ MOD 設計の基本原則

### Wasm3 サンドボックスの制約に合わせる

[`mod.py`](../../tools/mod.py) は `-nostdlib -ffreestanding -fno-builtin -fno-exceptions -fno-rtti`・メモリ上限 512 KiB でコンパイルし、[`mod_loader.cpp`](../../components/mod_loader/mod_loader.cpp) はイベント 1 回あたり 2,000,000 ガスを上限としています。

- 標準ライブラリ（`std::string`、`std::vector`、`printf` 等）や例外・RTTI に依存せず、固定長配列、`stackchan::Text`、`stackchan::Bytes`、SDK 補助型（`JsonView`, `MessageBuffer<N>`, `Http::Request<N>`）を使います。
- 1 回のコールバックを短く保ちます。重い初期化や多数ウィジェットの生成はタイマーで分割してください（例：[`media_player/players.hpp`](../../../../packages/examples/media_player/players.hpp) は `screen.schedule(1)` で段階構築しています）。
- 外部応答を待つビジーループは書かず、`ctx.lifecycle.schedule(delayMs)` と `onTimer` で状態遷移させます。

### `StackchanContext` を窓口にし、必ず `Result` を確認する

LCD・カメラ・マイク・スピーカー・サーボ・無線はホストと共有される単一の物理資源です。操作はすべて `StackchanContext`（および SDK ヘッダ）経由で行い、失敗し得る呼び出しは `Result<T, E>` / `Status` を返します。

- `isErr()` / `isOk()` で分岐するか、`.andThen(...)` で連鎖させます。
- `Mod` コールバックから `SC_OK` 以外を返すと MOD 自体が停止・解放されます。一時的な `SC_BUSY` や `SC_UNAVAILABLE` で動作を継続したい場合は、コールバック内で処理して吹き出し通知等を行い、`Status::ok({})` を返してください。
- 物理ボタン・頭部 `touchPanel`・`imu`・`camera` などの任意ハードウェアは、必ず `available()` を確認し、非対応時に起動失敗させないでください。CoreS3 では [`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) が `ctx.input.button.power` のみを提供するため、`onContextCreated` で `button.a` を必須にすると `SC_UNAVAILABLE` で起動失敗します。

### 単発リソースは即座に返し、複合初期化は `ModScope` を使う

MOD 終了時や異常停止時にホストが自動で全リソースを解放しますが、単発操作の借用はブロック終了時点で返却してください。

- **カメラ**：フレームごとに `frame.close()`、撮影終了時に `ctx.camera.stop()` を呼び、メモリと共有バスを解放します。
- **サーボ**：単発動作は `setTorque(true)` を残さず `temporary_motion::begin()` / `end()` で囲みます。
- **複数リソースの初期化**：`ModScope<N>` と `withResourceScope` を使うと、途中失敗時に確保済みの資源を逆順で自動解放できます。

### 常駐 MOD とミニアプリの使い分け

1 つの `.scmod` に、常駐機能（ドロワー項目、ボタン処理、定期タイマー、HTTP サーバー等）と最大 8 本のミニアプリ（`ctx.ui.miniApps.registerApp`）を同居させられます。Moddable JS 版と異なりミニアプリ専用の独立 `StackchanContext` は作られないため、`onMiniAppDispose` でミニアプリ固有のタイマーや音声を確実に停止してください。

## 3. 目的別レシピ

### クイックリファレンス

| やりたいこと | ヘッダ / API | ポイント |
| --- | --- | --- |
| ドロワーボタンと吹き出し | `mod.hpp`: `ui.addDrawerButton`, `ui.showBalloon` | `onDrawerAction` で押下を処理 |
| 表情・LED・単発の首動作 | `mod.hpp` + `temporary_motion.hpp` | 移動後に `temporary_motion::end()` |
| 同期タイムライン再生 | `scene.hpp`（`--std c++20`）: `SceneBuilder<Mask>` | 使う資源マスク `SC_RES_*` を型引数で宣言 |
| 顔画面 LCD のタップ | `mod.hpp`: `Mod::onTouchEnded` | CoreS3 顔画面の未消費タップ離上（`(x, y)` なし） |
| 顔ボタン（ボタン A の画面代替） | `mod.hpp`: `ui.addFaceButton`, `Mod::onFaceButton` | 顔画面上の押下/離上ボタン。CoreS3 で `button.a` 非対応時の代替 |
| 物理ボタン・頭部タッチ・IMU | `mod.hpp`（`inputs.hpp`）: `input.button.power` / `touchPanel` / `imu` | CoreS3 は `power` のみ提供。`touchPanel` は頭部センサー（LCD ではない）。先に `available()` を確認 |
| 発話・効果音・PCM 再生 | `mod.hpp`（`AudioLease`）または `koe.hpp` | `AudioLease` は `onSpeechEnded` で解放 |
| AI 音声会話 | `cascaded_conversation.hpp` / `live.hpp` | `readReply` を 0 まで読んで `close(drain)` |
| ミニアプリ画面と LCD 座標タッチ | `mod.hpp`: `ui.miniApps`, `onMiniAppTouch*` | 320×196 の座標付きタッチ・ウィジェット。詳細は [ミニアプリ](./mini-apps_ja.md) |
| ローカル HTTP サーバー | `http_server.hpp`: `web::HttpServerService` | `onTimer` で `poll`、平文 LAN 公開に注意 |
| 近距離通信（ESP-NOW / BLE） | `mod.hpp`: `connectivity.localPeer` | 詳細は [ローカルピア通信](./local-peer-communication_ja.md) |
| MP3 / Web ラジオ再生 | `media.hpp`: `media::MediaPlayer` | `onTimer` から `pump()` を継続呼び出し |
| カメラ撮影 | `mod.hpp`: `camera.start` / `capture` / `Frame::read` | `frame.close()` と `camera.stop()` を必ず実行 |
| Wi-Fi 待機と多言語化 | `mod.hpp`: `connectivity.network`, `i18n.localize` | 詳細は [ローカライズ](./localization_ja.md) |

### レシピ 1：ドロワーボタンの追加と吹き出し表示

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "my-mod:hello", "Say Hello", ""});
}

Status onAction(StackchanContext& ctx, uint16_t actionId) {
    if (actionId == 1)
        return ctx.ui.showBalloon("Hello from Drawer!");
    return Status::ok({});
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, onAction};
} // namespace
STACKCHAN_MOD(mod)
```

選択肢やカラーパレットを追加する場合は `DrawerChoices<N>` を `ctx.ui.addDrawerItem` に渡し、`onDrawerSelection` で受け取ります（[`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp) 参照）。

### レシピ 2：表情変更・LED 点灯・単発の首移動

`temporary_motion::setPose({yaw, pitch, roll, seconds})` は移動完了を待たずに即座に戻り、`temporary_motion::end()` は明示的にトルク保持（`setTorque(true)`）している場合を除いて直ちにサーボトルクを切ります。`setPose` の直後に `end()` を呼ぶと移動途中で脱力してしまうため、移動時間以上（`0.5f` 秒の移動なら 500 ms 以上、余裕を見て 600 ms など）を `ctx.lifecycle.schedule(...)` で待ってから `onTimer` で解放し、失敗時や `onClose` でも解放します。また、`end()` や `releaseMotion()` のエラーは握り潰さず、`end()` が成功した場合のみ `motionActive` を `false` にし、解放失敗時はエラーをそのまま返してホスト側のクリーンアップへ委ねます。

```cpp
#include "stackchan/mod.hpp"
#include "stackchan/temporary_motion.hpp"

namespace {
using namespace stackchan;

constexpr uint32_t kMotionReleaseDelayMs = 600; // 0.5 秒移動に対する 500 ms 以上の待機 + マージン
bool motionActive{};

Status releaseMotion(StackchanContext& ctx) {
    auto timer = ctx.lifecycle.cancelTimer();
    if (!motionActive)
        return timer;
    auto ended = temporary_motion::end();
    if (ended.isErr())
        return ended;
    motionActive = false;
    return timer;
}

Status greet(StackchanContext& ctx) {
    if (motionActive)
        return Status::ok({});

    ctx.face.setEmotion(Emotion::happy);
    ctx.lighting.lightOn("head", 0, 128, 255, 1000);

    if (temporary_motion::begin().isErr())
        return ctx.ui.showBalloon("Motion unavailable");
    motionActive = true;

    // sc_pose の角度はラジアン（{yaw, pitch, roll, seconds}）。
    auto moved = temporary_motion::setPose({0.3f, -0.1f, 0.0f, 0.5f});
    if (moved.isErr()) {
        auto released = releaseMotion(ctx);
        if (released.isErr())
            return released;
        return ctx.ui.showBalloon("Move failed");
    }
    if (ctx.lifecycle.schedule(kMotionReleaseDelayMs).isErr()) {
        auto released = releaseMotion(ctx);
        if (released.isErr())
            return released;
        return ctx.ui.showBalloon("Timer failed");
    }
    return Status::ok({});
}

Status setup(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "my-mod:greet", "Greet", ""});
}

Status onAction(StackchanContext& ctx, uint16_t actionId) {
    return actionId == 1 ? greet(ctx) : Status::ok({});
}

Status onTimer(StackchanContext& ctx) {
    return releaseMotion(ctx);
}

Status onClose(StackchanContext& ctx) {
    return releaseMotion(ctx);
}

constexpr Mod mod{nullptr, setup, nullptr, onClose, onAction, onTimer};
} // namespace
STACKCHAN_MOD(mod)
```

> [!WARNING]
> `sc_pose` の角度は度数法ではなく**ラジアン**です（`+yaw` が左向き、`+pitch` が下向き。詳細は [座標系とモーション](./api_ja.md#座標系とモーション)）。個体やサーボ構成により首の機械的可動域は異なるため、最初は小さい角度（例：yaw は ±0.5 rad 程度以内、pitch は可動範囲内の小さい角度、2 軸機体では `roll = 0.0f`）から確認し、USB ケーブルや筐体との干渉・突き当てを避けてください。

### レシピ 3：同期シーンの再生（C++20）

`--std c++20` を指定してビルドします。`SceneBuilder<Mask>` は、追加するトラックが宣言した資源マスクに含まれることをコンパイル時に検証します。

```cpp
#include "stackchan/scene.hpp"

namespace {
using namespace stackchan;

SceneHandle activeScene;

Status playGreeting(StackchanContext& ctx) {
    SceneBuilder<SC_RES_EXPRESSION | SC_RES_EFFECT> builder({.durationMs = 1200});
    auto status = builder.addExpression(0, Emotion::happy)
                      .andThen([&] { return builder.addEffect(0, "heart"); })
                      .andThen([&] { return builder.addExpression(600, Emotion::neutral); })
                      .andThen([&] { return builder.addMarker(1200, 1); });
    if (status.isErr())
        return status;
    auto built = builder.build();
    if (built.isErr())
        return Status::err(built.error());
    auto started = Scene::start(built.value());
    if (started.isErr())
        return ctx.ui.showBalloon("Scene busy");
    activeScene = started.value();
    return Status::ok({});
}
} // namespace
```

### レシピ 4：CoreS3 の入力処理（LCD タップ・ボタン A 代替の顔ボタン・Power ボタン・頭部タッチ）

前面 LCD と物理入力は API が分かれています（一覧は [API リファレンス — 入力とタッチの使い分け](./api_ja.md#入力とタッチの使い分けlcd-タップ顔ボタンミニアプリ物理入力) を参照）。

- **顔画面 LCD のタップ**：`Mod::onTouchEnded(ctx)` を使います（CoreS3 で常時利用可能。他 UI に消費されなかったタップ離上で発火、座標なし）。
- **顔ボタン（ボタン A 非対応時の代替）**：`ctx.input.button.a.available()` が `false` のときに `ctx.ui.addFaceButton(...)` を配置し、`Mod::onFaceButton(ctx, token, pressed)` で押下・離上を受けます（[`packages/examples/ai_conversation/ptt/mode.hpp`](../../../../packages/examples/ai_conversation/ptt/mode.hpp) と同じパターン）。
- **ミニアプリの座標付き LCD タッチ**：`Mod::onMiniAppTouchBegin` / `onMiniAppTouch` または `MainScreen` ウィジェットコールバックを使います。
- **物理ボタンと頭部センサー**：[`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) が CoreS3 で提供する物理ボタンは **`ctx.input.button.power` のみ**（`a` / `b` / `c` は非対応）。また、`ctx.input.touchPanel` は頭部の静電容量センサーであり、**前面 LCD のタッチ画面ではありません**。

以下は C++17 でそのままビルドできる完結したサンプルです。`my_inputs.cpp` 等に保存し、`python3 ports/esp_idf/tools/mod.py build my_inputs.cpp -o my_inputs.scmod` でビルドできます。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

StackchanContext* robot{};
uint32_t faceBtnToken{};
bool hasButtonA{}, hasPower{}, hasHeadTouch{};

void onActionPress(bool pressed) {
    if (robot)
        robot->ui.showBalloon(pressed ? Text{"Action pressed"} : Text{"Action released"});
}

void onButtonA(const InputEvent& ev) {
    onActionPress(ev.pressed != 0);
}

void onPowerButton(const InputEvent& ev) {
    if (robot && ev.pressed)
        robot->ui.showBalloon("Power button pressed");
}

void onHeadTouch(const InputEvent& ev) {
    if (!robot)
        return;
    if (ev.code == SC_RELEASE && ev.has_tap)
        robot->ui.showBalloon("Head tapped");
    else if (ev.code == SC_FORWARD_SWIPE)
        robot->ui.showBalloon("Head swiped forward");
}

Status setup(StackchanContext& ctx) {
    robot = &ctx;

    // CoreS3 には物理ボタン A がないため、顔画面上のボタンへフォールバックする。
    auto aOk = ctx.input.button.a.available();
    if (aOk.isOk() && aOk.value()) {
        if (ctx.input.button.a.onEvent(onButtonA).isOk())
            hasButtonA = true;
    } else {
        auto btn = ctx.ui.addFaceButton({0, 88, 168, 144, 40, 0x21a8, 0x134e, 0xffff, "Action"});
        if (btn.isErr())
            return Status::err(btn.error());
        faceBtnToken = btn.value();
    }

    // CoreS3 の main/stackchan_inputs.cpp が提供する物理ボタンは power のみ。
    auto pwrOk = ctx.input.button.power.available();
    if (pwrOk.isOk() && pwrOk.value() && ctx.input.button.power.onEvent(onPowerButton).isOk())
        hasPower = true;

    // 任意の頭部静電容量タッチセンサー（前面 LCD とは別）。
    auto panelOk = ctx.input.touchPanel.available();
    if (panelOk.isOk() && panelOk.value()) {
        if (ctx.input.touchPanel.start().isOk() && ctx.input.touchPanel.subscribe(onHeadTouch).isOk())
            hasHeadTouch = true;
    }

    return ctx.ui.showBalloon("Tap face, Action, or Power");
}

Status onFaceTap(StackchanContext& ctx) {
    return ctx.ui.showBalloon("Face LCD tapped");
}

Status onFaceButton(StackchanContext&, uint32_t token, bool pressed) {
    if (faceBtnToken && token == faceBtnToken)
        onActionPress(pressed);
    return Status::ok({});
}

Status teardown(StackchanContext& ctx) {
    if (hasButtonA)
        ctx.input.button.a.onEvent(nullptr);
    if (hasPower)
        ctx.input.button.power.onEvent(nullptr);
    if (hasHeadTouch)
        ctx.input.touchPanel.close();
    if (faceBtnToken)
        ctx.ui.removeFaceButton(faceBtnToken);
    hasButtonA = hasPower = hasHeadTouch = false;
    faceBtnToken = 0;
    robot = nullptr;
    return Status::ok({});
}

constexpr Mod makeMod() {
    Mod m{};
    m.onContextCreated = setup;
    m.onTouchEnded = onFaceTap;
    m.onClose = teardown;
    m.onFaceButton = onFaceButton;
    return m;
}

constexpr Mod mod = makeMod();
} // namespace
STACKCHAN_MOD(mod)
```

### レシピ 5：発話・効果音・日本語音声合成

非同期の発話や効果音には `AudioLease` を使い、`onSpeechEnded` でリースを閉じます。同期的な日本語音声合成には [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp) の `voice::speakJapanese` も使えます。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speechLease;

Status speakHello(StackchanContext& ctx) {
    auto lease = ctx.audio.acquire(AudioChannel::speech);
    if (lease.isErr())
        return ctx.ui.showBalloon("Audio busy");
    speechLease = lease.value();
    auto started = speechLease.startSay("こんにちは");
    if (started.isErr()) {
        speechLease.close();
        return ctx.ui.showBalloon("Speech failed");
    }
    return Status::ok({});
}

Status onSpeechEnded(StackchanContext&, SpeechEnded) {
    return speechLease.close();
}
} // namespace
```

ビープ音は `AudioChannel::sfx` を取得して `playSfx({880, 200})` を呼びます。

### レシピ 6：AI 音声会話（Cascaded / Live WebRTC）

- **Cascaded（押して話す）**：STT・Agent・TTS プロバイダと `voice::CascadedConversation`（[`cascaded_conversation.hpp`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp)）を組み合わせます。再生を最後まで流して終了する場合は `readReply` が `0` を返すまで PCM を読み、`close({CloseOptions::Mode::drain})` を呼びます（`timeoutMs` は `0` のみ有効）。
- **Live WebRTC**：[`live.hpp`](../../../../sdk/core/include/stackchan/live.hpp)（`live::configured()`, `live::open(...)`, `live::nextEvent(...)`, `live::close()`）でホスト管理のセッションを開きます。
- 実装全体は [`packages/examples/ai_conversation/mod.cpp`](../../../../packages/examples/ai_conversation/mod.cpp) を参照してください。

### レシピ 7：ランチャー向けミニアプリの登録

`ctx.ui.miniApps.registerApp({handle, id, title, icon, 0})` で最大 8 本のミニアプリを登録し、`MiniAppCanvas` または `ctx.ui.miniApps.openWidgets` で描画します。詳細は [ミニアプリ](./mini-apps_ja.md) および [`packages/examples/stackchan_minigames/mod.cpp`](../../../../packages/examples/stackchan_minigames/mod.cpp) を参照してください。

### レシピ 8：ローカル HTTP サーバーの起動

[`http_server.hpp`](../../../../sdk/core/include/stackchan/http_server.hpp) はホスト側でリクエストを受信キューに蓄えるため、`onTimer` から定期的に `poll` します。

```cpp
#include "stackchan/http_server.hpp"

namespace {
using namespace stackchan;

web::HttpServerService<2, 1024> server;
bool running{};

web::Response statusRoute(StackchanContext&, const web::Request&) {
    return web::Response::object(R"({"device":"Stack-chan","status":"ready"})");
}

Status setup(StackchanContext& ctx) {
    server.get("/status", statusRoute);
    if (server.open(8080).isErr())
        return ctx.ui.showBalloon("HTTP open failed");
    running = true;
    return ctx.lifecycle.schedule(50);
}

Status tick(StackchanContext& ctx) {
    if (!running)
        return Status::ok({});
    server.poll(ctx);
    return ctx.lifecycle.schedule(50);
}

Status close(StackchanContext&) {
    running = false;
    return server.close();
}

constexpr Mod mod{nullptr, setup, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
```

平文 HTTP は同一 LAN 内の端末から到達可能です。機密情報や危険な操作を無認証で公開せず、試験後はサーバーを停止してください（[`packages/examples/mcp/mod.cpp`](../../../../packages/examples/mcp/mod.cpp) も参照）。

### レシピ 9：近距離デバイスとの通信（ローカルピア）

```cpp
constexpr sc_peer_open options{"com.example.my-mod", "my-stackchan", "", 2}; // 0/1: ESP-NOW, 2: BLE
auto opened = ctx.connectivity.localPeer.open(options);
if (opened.isOk()) {
    sc_peer_list list{};
    opened.value().discover(list, 1000);
}
```

詳細は [ローカルピア通信](./local-peer-communication_ja.md) および [`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp) を参照してください。

### レシピ 10：MP3・Web ラジオのストリーミング再生

[`media.hpp`](../../../../sdk/core/include/stackchan/media.hpp) の `media::MediaPlayer` を使い、`onTimer` で `player.pump()` を呼び出して返却された待機ミリ秒で次タイマーを予約します。リダイレクト処理・シーク対応 Podcast・Web ラジオの実例は [`packages/examples/media_player/mod.cpp`](../../../../packages/examples/media_player/mod.cpp) にあります。

### レシピ 11：カメラで 1 枚撮影して即座に解放する

```cpp
#include "stackchan/mod.hpp"

stackchan::Status snap(stackchan::StackchanContext& ctx) {
    using namespace stackchan;
    auto present = ctx.camera.available();
    if (present.isErr() || !present.value())
        return ctx.ui.showBalloon("Camera unavailable");

    constexpr Camera::Options opts{160, 120, SC_RGB565_LE};
    if (ctx.camera.start(opts).isErr())
        return ctx.ui.showBalloon("Camera start failed");

    auto captured = ctx.camera.capture(opts);
    if (captured.isErr()) {
        auto stopped = ctx.camera.stop();
        return stopped.isErr() ? stopped : Status::err(captured.error());
    }

    auto frame = captured.value();
    Camera::Frame::Chunk<1024> chunk{};
    auto first = frame.read(0, chunk);
    auto closed = frame.close();
    auto stopped = ctx.camera.stop();
    if (closed.isErr())
        return closed;
    if (stopped.isErr())
        return stopped;
    if (first.isErr())
        return Status::err(first.error());
    return ctx.ui.showBalloon("Photo captured");
}
```

### レシピ 12：Wi-Fi 接続待機と多言語文字列の取得

```cpp
auto net = ctx.connectivity.wait(5000);
if (net.isOk() && net.value() == NetworkState::connected) {
    MessageBuffer<128> buf;
    auto msg = ctx.i18n.localize("status.connected", buf);
    if (msg.isOk())
        ctx.ui.showBalloon(msg.value());
}
```

MOD 独自の翻訳カタログを `ctx.i18n.useCatalog` で登録する方法は [ファームウェアのローカライズ](./localization_ja.md) を参照してください。

## 4. よくあるエラーと対処

### ビルド時の問題

| 症状 | 原因 | 対処 |
| --- | --- | --- |
| `SceneBuilder` や `requires` で構文エラー | 既定の C++17 でビルドしている | `mod.py build` に `--std c++20` を付ける |
| `memcpy` / `__cxa_*` / `operator new` 等の未定義シンボル | 標準ライブラリ・例外・RTTI を使っている | STL・例外・RTTI を外し、`detail::copy` や固定長配列を使う |
| `wasm-ld` が見つからない / リンク失敗 | `clang++` と `wasm-ld` のバージョンや PATH 不一致 | `--compiler` と `--linker /path/to/wasm-ld` を明示する |
| `.scmod` が 512 KiB を超える | 大きな埋め込みデータがある | 画像・テーブルを削減する（`mod.py` は `-Oz` と `--strip-all` 適用済み） |

### 実行時・書き込み時の問題

| 症状 | 原因 | 対処 |
| --- | --- | --- |
| 音声・カメラ・首・シーンで `SC_BUSY` | 先行処理が未完了、または実行中 `Scene` が首/LED を専有 | 実行中フラグで多重起動を防ぎ、先行ハンドルを閉じてから開始する |
| イベントが Wasm3 のガス上限でトラップする | 1 コールバック内の処理過多や大きな構造体の値コピー | `ctx.lifecycle.schedule(1)` で分割実行し、大きな構造体は参照・ポインタで渡す |
| 起動時に `USB recovery: install a MOD` と表示 | `mod_a` / `mod_b` 双方の検証または起動処理（`onLaunch` / `onContextCreated`）が失敗（CoreS3 で非対応の `ctx.input.button.a` を必須にして `SC_UNAVAILABLE` を返した場合など） | 画面の `A:` / `B:` またはシリアルの `mod-boot: reject` を確認。`available()` で確認して `addFaceButton` / `onTouchEnded` に代替したうえで再度 `mod.py install` する |
| 前面 LCD をタップしても `ctx.input.touchPanel` が反応しない | `touchPanel` は任意の頭部静電容量センサーであり、前面 LCD ではない | 顔画面タップは `Mod::onTouchEnded`、顔画面上のボタンは `ctx.ui.addFaceButton` + `onFaceButton`、ミニアプリ内は `onMiniAppTouch*` を使う |
| `MOD slots changed. Reboot and retry installation.` | SD カード側の MOD 切替と競合した | SD の MOD メニューを操作せず本体を再起動し、`mod.py install` をやり直す |
