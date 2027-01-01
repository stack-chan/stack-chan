# ミニアプリ（ESP-IDF / C++ MOD）

ESP-IDF C++ ホストの**ミニアプリ**は、顔画面を一時的に置き換え、上部 AppBar の下に専用画面を表示する機能です。C++ 版では Moddable の Piu ではなく、ホスト提供の **テキストビュー**・**`MiniAppCanvas`**・**ウィジェット画面（`openWidgets`）** の 3 系統で描画します。

## 画面領域・座標系・AppBar の挙動

CoreS3（320×240）では、上部 44 px（`y = 0..43`）をホスト所有の AppBar が占有し、下部 **320×196**（`MiniApps::width`, `MiniApps::height`）がミニアプリの描画・タッチ領域になります（[`drawer_model.cpp`](../../components/expression/drawer_model.cpp)、[`mini_canvas.cpp`](../../components/expression/mini_canvas.cpp)）。

```text
画面全体（320 × 240）
├── AppBar（y = 0..43、ホスト所有：戻るボタン + タイトル）
├── ミニアプリ領域（y = 44..239、320 × 196、ホスト側でクリップ）
│   └── setView テキスト / MiniAppCanvas / openWidgets ウィジェットツリー
└── Drawer オーバーレイ（ホスト所有）
```

- **座標系**：`MiniAppCanvas` の描画座標、`openWidgets` のウィジェット座標、および `onMiniAppTouchBegin(ctx, x, y)` / `onMiniAppTouch(ctx, x, y)` に渡る `(x, y)` は、いずれも**ミニアプリ領域の左上を `(0, 0)` とする相対座標**（`0 <= x < 320`, `0 <= y < 196`）です。領域外への描画はホスト側でクリップされます。
- **AppBar と画面遷移**：
  - 顔画面で顔をタップすると AppBar が 4 秒間表示されます。ミニアプリが 1 本以上登録されている場合、ドロワーボタンと並んでアプリ一覧ボタンが表示されます。
  - ランチャーおよびミニアプリ実行中は左上に「戻る」ボタンが常時表示され、タップするとミニアプリを破棄して顔画面へ戻ります。
- **`ctx.ui.setMain` との違い**：`ctx.ui.setMain` は `screenBackground` ウィジェットを使うことで 320×240 の全画面（AppBar 非表示）にできますが、ミニアプリ内の `openWidgets` では `SC_WIDGET_SCREEN_BACKGROUND` が拒否（`SC_INVALID`）され、AppBar の「戻る」導線が常に保護されます。

## 描画方式と制限

用途に応じて次の方式を使い分けます（[`mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp)、[`main_screen.hpp`](../../../../sdk/core/include/stackchan/main_screen.hpp)）。

| 方式 | 主な API | 上限・制約 | 適した用途 |
| --- | --- | --- | --- |
| テキストビュー | `ctx.ui.miniApps.setView({handle, text})` | UTF-8 最大 256 バイト、自動折り返し・改行対応 | 状態表示・簡易情報画面 |
| `MiniAppCanvas` | `setSprite`, `present`, `scheduleFrame` | 1 フレーム最大 **128 コマンド**、RGB565 スプライト最大 **16 スロット**（各最大 64×64、総計 16,384 px）、ホスト側 3 重バッファ。**`label()` は ASCII 32〜126 のみ**（非 ASCII は `SC_INVALID`） | ゲーム・高頻度アニメーション（例：`stackchan_minigames`） |
| ウィジェット画面 | `ctx.ui.miniApps.openWidgets(handle, MainScreen)` | 同時最大 **16 ノード**（`SC_WIDGET_LIMIT`）。ボタン・ラベル・スライダー・スクロール領域・64×64 サムネイル・タイムライン対応。CJK 表示可 | プレイヤー・設定 UI（例：`media_player`） |
| `MainScene3D` | `openWidgets` で得た `MainScreenHandle::present` | 320×196、最大128三角形（子Wasmは64）、RGB565、不透明、カメラ指定 | 3Dモデル・短編。詳しくは [3D描画API](scene3d_ja.md) |

## 登録とライフサイクル

### 登録規則（`ctx.ui.miniApps.registerApp`）

1 つの MOD から最大 **8 本**まで登録できます（[`drawer_model.hpp`](../../components/expression/include/stackchan/drawer_model.hpp)）。

- `handle`：`1..65535` の一意な識別子
- `id`：小文字英数字 `[a-z0-9]` と区切り文字 `.` / `_` / `-` のみ（最大 64 バイト、一意）
- `title`：前後空白除去後 32 文字以内（ランチャーでは `strcmp` 昇順に整列）
- `icon`：`SC_MINI_ICON_*`（[`mod_abi.h`](../../../../abi/include/stackchan/mod_abi.h)）

実行中のアプリに対して `ctx.ui.miniApps.unregisterApp(id)` や `ctx.ui.miniApps.close()` を呼んだ場合も、ホストが顔画面へ戻したうえで `onMiniAppDispose` を実行します。

### Canvas 型ミニアプリの最小構成

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

constexpr uint16_t kApp = 1;
// 矩形 1 + "TAP TO MOVE"（空白を含む 11 文字）= 12 コマンド分の容量を確保
MiniAppCanvas<12> canvas;
bool active{};
int16_t boxX = 20;

Status render(StackchanContext& ctx) {
    canvas.clear(kApp, 0x0000);
    return canvas.rect(boxX, 80, 40, 40, 0x07e0)
        .andThen([&] { return canvas.label(16, 16, "TAP TO MOVE", 0xffff, 1); })
        .andThen([&] { return ctx.ui.miniApps.present(canvas); });
}

Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({kApp, "example.mover", "Mover", SC_MINI_ICON_PLAY, 0});
}

Status onCreate(StackchanContext& ctx, uint16_t id) {
    if (id != kApp)
        return Status::err(SC_INVALID);
    active = true;
    boxX = 20;
    return render(ctx);
}

Status onTouchBegin(StackchanContext& ctx, uint16_t x, uint16_t) {
    if (!active)
        return Status::ok({});
    boxX = x > 280 ? 280 : int16_t(x);
    return render(ctx);
}

Status onDispose(StackchanContext&, uint16_t id) {
    if (id == kApp)
        active = false;
    return Status::ok({});
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, onCreate, onDispose, nullptr, nullptr, onTouchBegin};
} // namespace
STACKCHAN_MOD(mod)
```

定期更新が必要な場合は `ctx.ui.miniApps.scheduleFrame(kApp, 40)` を呼び、`onMiniAppFrame` で次フレームを描画します。ウィジェット型を使う場合は `onMiniAppCreate` 内で `ctx.ui.miniApps.openWidgets(id, MainScreen{...})` を呼び、`onTap` / `onSlide` / `onClose` で操作を処理します（実装例：[`packages/examples/media_player/players.hpp`](../../../../packages/examples/media_player/players.hpp)）。

### リソース管理の注意点

Moddable JS 版とは異なり、C++ 版ではミニアプリ専用の独立 `StackchanContext` は生成されません。ミニアプリ内で開始したタイマー、音声再生、入力購読などの状態は、`onMiniAppDispose`（ウィジェット画面では `MainScreen::onClose` も併用）で確実に停止・初期化してください。なお、`scheduleFrame` で予約したフレームタイマーはホストが `onMiniAppDispose` 前に自動で取り消します。

## パッケージ形式・サンプル状況・分離（サンドボックス）の範囲

### 外部ミニアプリ専用 archive は非対応

Moddable JS 版の「`miniapp` モジュール単体の外部 `.xsa` archive」や JS `Compartment` による分離読み込みは、C++ 版にはありません。C++ 版ではすべてのミニアプリを通常の `.scmod` パッケージ内の `Mod` から登録します。複数のミニアプリを 1 つの `.scmod` にまとめることは可能で、SD カード（`/sdcard/mods/*.scmod`）からの入れ替えも `.scmod` 単位で行います。

### 収録サンプルの対応状況

- [`packages/examples/stackchan_minigames/mod.cpp`](../../../../packages/examples/stackchan_minigames/mod.cpp)：`ｽﾀｯｸﾁｬﾝ JUMP` と `ｽﾀｯｸﾁｬﾝ CATCH` の 2 本を 1 つの `.scmod` に収録（`MiniAppCanvas` + `MiniAppSprite` 利用）。Moddable 版の **UI Playground** と **Touch Check** は未移植です。
- [`packages/examples/media_player/mod.cpp`](../../../../packages/examples/media_player/mod.cpp)：`Podcast` と `WebRadio` の 2 本を収録（`openWidgets` 利用）。

### 分離境界とセキュリティの保証範囲

C++ MOD はすべて `wasm3` インタプリタ上で動作し、以下の隔離を受けます（[`mod_loader.cpp`](../../components/mod_loader/mod_loader.cpp)）。

- Wasm メモリ上限 512 KiB、テーブル要素 256、イベント 1 回あたり 2,000,000 ガスの制限
- `stackchan::call` ABI の境界チェックと、コマンド配列（`MiniAppCanvas`）・定型ノード（`WidgetTree`）の検証のみを通じた描画（ホスト内部オブジェクトや生ポインタへは到達不可）

一方で、同一の `.scmod` はネットワーク・音声・サーボ・設定を含む MOD API 全体を呼び出せるため、**未信頼の `.scmod` を安全に隔離する権限境界ではありません**。信頼できるコードのみをインストールしてください。

## 描画負荷と性能確認の方法

C++ ホストの描画タスク（[`stackchan_mod.cpp`](../../main/stackchan_mod.cpp)）は 320×30 px のストリップ単位で ShapoGFX / スキャンライン描画を行い、約 40 ms 周期（約 25 FPS）で LCD へ転送します。Moddable 版の Piu 多層ベンチマーク（`benchmark:mini-app-layers`）は非対応です。

C++ 版では次の手段で負荷と動作を確認します。

1. **実機でのフレーム計測 API**：MOD から `ctx.ui.beginFrameWindow()` → 一定時間動作 → `ctx.ui.endFrameWindow()` を呼ぶと、完了フレーム数（`frames`）、経過時間（`elapsed_us`）、最大フレーム間隔（`max_gap_us`）を取得できます。累計フレーム数は `ctx.ui.renderedFrames()` で参照できます。
2. **ガス上限の回避**：ウィジェット数が多い画面を 1 コールバックで全生成すると 2,000,000 ガスを超えやすくなります。[`media_player/players.hpp`](../../../../packages/examples/media_player/players.hpp) のように `screen.schedule(1)` で複数回に分けて構築してください。
3. **ビルドと実機での動作確認**：
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/stackchan_minigames/mod.cpp --std c++20 -o minigames.scmod
   python3 ports/esp_idf/tools/mod.py install minigames.scmod --port PORT
   ```
   導入後、顔タップ → AppBar のアプリ一覧ボタンから `ｽﾀｯｸﾁｬﾝ JUMP` / `ｽﾀｯｸﾁｬﾝ CATCH` を起動し、タップ応答、フレーム更新、AppBar の「戻る」ボタンで顔画面へ滞りなく戻ることを確認します。ホスト側の PC 描画・入力試験については [`firmware/ports/esp_idf/README.md`](../../README.md) を参照してください。
