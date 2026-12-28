# ファームウェアのローカライズ（ESP-IDF / C++ MOD）

[English](./localization.md)

ESP-IDF C++ ホストは日本語（`ja`）、英語（`en`）、簡体字中国語（`zh-CN`）の 3 言語に対応しています。ホスト組み込み文字列と MOD 独自の翻訳は分離管理され、`ctx.i18n`（[`i18n.hpp`](../../../../sdk/core/include/stackchan/i18n.hpp)）から共通の手順で取得できます。

## 対応ロケールと正規化規則

起動時に [`stackchan_mod.cpp`](../../main/stackchan_mod.cpp) が NVS の `ui` 名前空間から `language` を読み込み、[`localization.cpp`](../../components/expression/localization.cpp) の `normalizeLocale` で次のように正規化します。

- 前後の ASCII 空白を除去し、`-` または `_` より前の言語タグを取り出す
- `en`（大文字小文字不問）→ `Locale::en`（`SC_EN`）
- `zh`（大文字小文字不問）→ `Locale::zhCN`（`SC_ZH_CN`）
- それ以外（空文字・未設定を含む）→ `Locale::ja`（`SC_JA`）

## MOD からの利用方法（`ctx.i18n`）

Moddable JS 版の `strings/*.json` + `mcrun` コンパイルに代わり、C++ MOD では翻訳カタログを `constexpr stackchan::Translation` 配列としてソースコード内に定義し、`ctx.i18n.useCatalog(...)` で登録します。

各 `Translation` 要素は、キーに対して **`{ja, en, zh-CN}`** の順に 3 言語の UTF-8 文字列を持ちます。

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

constexpr Translation catalog[] = {
    {"weather.drawer.forecast", {"天気", "Weather", "天气"}},
    {"weather.temperature", {"気温: {value}°C", "Temperature: {value}°C", "气温: {value}°C"}},
};

Status setup(StackchanContext& ctx) {
    ctx.i18n.useCatalog(catalog);

    MessageBuffer<128> buf;
    const LocalizationValue args[] = {{"value", 23.5}};
    auto text = ctx.i18n.localize("weather.temperature", buf, args, 1);
    if (text.isErr())
        return Status::err(text.error());
    return ctx.ui.showBalloon(text.value());
}

constexpr Mod mod{nullptr, setup};
} // namespace
STACKCHAN_MOD(mod)
```

複数画面での実例は [`packages/examples/media_player/messages.hpp`](../../../../packages/examples/media_player/messages.hpp) と [`players.hpp`](../../../../packages/examples/media_player/players.hpp) を参照してください。

### 解決順序とフォーマット制約

`ctx.i18n.localize(key, buffer, values, valueCount)` は次の優先順位で文言を解決します。

1. `ctx.i18n.useCatalog(...)` で登録した MOD カタログ（キー完全一致）
2. ホスト組み込みカタログ（[`host_messages.inc`](../../components/expression/host_messages.inc)）
3. 未翻訳の `key` 文字列そのもの

[`i18n.hpp`](../../../../sdk/core/include/stackchan/i18n.hpp) と [`localization.cpp`](../../components/expression/localization.cpp) の制約は次のとおりです。

- `MessageBuffer<N>` は `16 <= N <= 1024` バイトを指定します。リクエストと展開後 UTF-8 の双方に同じバッファを使うため、容量不足時は `SC_LIMIT` を返します。
- 引数 `LocalizationValue` は 1 回あたり最大 **8 個**（文字列 `Text` または数値 `double`）。
- プレースホルダは `{name}` 形式で、`name` は英字（`A-Z`, `a-z`）で始まり英数字と `_` が使えます。一致する引数がないプレースホルダはそのまま残ります。
- ホストのキーと衝突しないよう、MOD 固有キーには `weather.*` や `podcast.*` のようなプレフィックスを付けてください。
- 現在の言語は `ctx.i18n.locale()` で取得できます。`ctx.i18n.setLocalizationLanguage(code)` は実行中の言語を即座に切り替えますが、再起動後も維持したい場合は [`preferences.hpp`](../../../../sdk/core/include/stackchan/preferences.hpp) で `ui` / `language` を保存してください。

## 描画先ごとのフォントと制限事項

`localize()` は任意の UTF-8 文字列を返しますが、画面に正しく表示できるかは描画先の組み込みビットマップフォントの収録グリフに依存します。

| 描画先 | 使用フォント | 未収録文字の挙動・制限 |
| --- | --- | --- |
| 吹き出し（`showBalloon`, `showBalloonLines`） | `balloon.bin` の `k8x12`（[`balloon.cpp`](../../components/expression/balloon.cpp)） | 未収録文字は `?` で描画 |
| ドロワー・ミニアプリ一覧・`setView`・ウィジェット | `k8x12` → `drawer_font.bin`（Noto Sans CJK SC 2.004 Regular サブセット 14px、設定系ウィジェットは `settings_font.bin` も参照）（[`drawer_glyph.hpp`](../../components/expression/drawer_glyph.hpp)、[`stackchan_widget_font.hpp`](../../main/stackchan_widget_font.hpp)） | 未収録文字は `?` で描画 |
| `MiniAppCanvas::label` | `drawer_font.bin` の ASCII 32〜126（[`mini_canvas.cpp`](../../components/expression/mini_canvas.cpp)） | **ASCII のみ対応**。非 ASCII 文字を渡すと `SC_INVALID` |

Moddable JS 版との主な違い・非対応事項：

- **MOD への独自フォント同梱は非対応**：C++ MOD（`.scmod`）にカスタムフォントを含める仕組みはありません。ホスト組み込みフォントに含まれない漢字・記号は `?` になります。
- **言語変更時の自動再描画は行われない**：ドロワー項目、登録済みミニアプリ名、表示中の吹き出しやウィジェットラベルは具体的な文字列を保持するため、言語切替後は MOD 側で再設定・再構築してください。
- **ミニアプリでの日本語・中国語表示**：`MiniAppCanvas::label` は ASCII 専用のため、CJK 文字列を表示する場合は `ctx.ui.miniApps.openWidgets(...)`、`ctx.ui.miniApps.setView(...)`、またはビットマップ化した `MiniAppSprite` を使ってください。

## ホスト UI 文字列の追加手順

ホスト側の固定文言は [`firmware/ports/esp_idf/components/expression/host_messages.inc`](../../components/expression/host_messages.inc) に定義されています。

```cpp
{"example.greeting",{"こんにちは","Hello","你好"}},
```

- **キーの ASCII 昇順を必ず維持してください。** [`localization.cpp`](../../components/expression/localization.cpp) は `std::lower_bound` で二分探索するため、順序が崩れると検索に失敗します。
- 3 言語（`ja`, `en`, `zh-CN`）をすべて揃え、`{name}` プレースホルダ名を統一します。
- 追加した日本語・簡体字中国語の文字が `balloon.bin` / `drawer_font.bin` / `settings_font.bin` に含まれることを確認し、不足する場合はホスト側フォント資産を更新します。

## 確認方法

1. `media.scmod` を導入する**前に**、初期 MOD の設定画面で言語（`ja`・`en`・`zh-CN`）を切り替えて NVS（`ui` / `language`）へ保存します（`media_player` には言語設定 UI がないため、確認したい言語ごとに初期 MOD 側で保存します）。
2. ローカライズを使用する MOD（例：[`media_player`](../../../../packages/examples/media_player/mod.cpp)）をビルドして実機へ導入します。
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/media_player/mod.cpp --std c++20 -o media.scmod
   python3 ports/esp_idf/tools/mod.py install media.scmod --port PORT
   ```
3. プレースホルダ置換（`{value}`、`{percent}` 等）の結果と、CoreS3 実機画面で `?` に文字化けしていないことを目視確認します。

> [!NOTE]
> 別のテスト MOD から `ctx.i18n.setLocalizationLanguage(...)` だけを呼んでも、変更は RAM 上の現在の実行にのみ反映され、再起動や `mod.py install` による別 MOD 導入後には引き継がれません。MOD 切替後も言語を維持する場合は初期 MOD の言語設定、または [`preferences.hpp`](../../../../sdk/core/include/stackchan/preferences.hpp) で NVS の `ui` / `language` へ保存してください（`setLocalizationLanguage(...)` 単体は同一テスト MOD 内での即時確認にのみ有効です）。
