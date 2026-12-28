# Firmware Localization (ESP-IDF / C++ MOD)

[日本語](./localization_ja.md)

The ESP-IDF C++ host supports Japanese (`ja`), English (`en`), and Simplified Chinese (`zh-CN`). Host strings and MOD-defined translations are kept separate and resolved through `ctx.i18n` ([`i18n.hpp`](../../../../sdk/core/include/stackchan/i18n.hpp)).

## Supported Locales and Normalization

At boot, [`stackchan_mod.cpp`](../../main/stackchan_mod.cpp) reads the `language` key from the `ui` NVS namespace and normalizes it in [`localization.cpp`](../../components/expression/localization.cpp):

- Trims leading/trailing ASCII whitespace and extracts the primary subtag before `-` or `_`.
- `en` (case-insensitive) -> `Locale::en` (`SC_EN`)
- `zh` (case-insensitive) -> `Locale::zhCN` (`SC_ZH_CN`)
- Anything else (including empty or unset) -> `Locale::ja` (`SC_JA`)

## MOD Localization API (`ctx.i18n`)

Unlike the Moddable JS port (which compiles `strings/*.json` files via `mcrun`), a C++ MOD embeds its catalog directly in source code as a `constexpr stackchan::Translation` array and registers it with `ctx.i18n.useCatalog(...)`.

Each `Translation` entry maps a key to three UTF-8 strings ordered **`{ja, en, zh-CN}`**:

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

For a full multi-screen example, see [`packages/examples/media_player/messages.hpp`](../../../../packages/examples/media_player/messages.hpp) and [`players.hpp`](../../../../packages/examples/media_player/players.hpp).

### Lookup Order and Formatting Rules

`ctx.i18n.localize(key, buffer, values, valueCount)` resolves strings in this order:

1. The MOD catalog registered via `ctx.i18n.useCatalog(...)` (exact key match)
2. The host built-in catalog in [`host_messages.inc`](../../components/expression/host_messages.inc)
3. The untranslated `key` itself

Constraints enforced by [`i18n.hpp`](../../../../sdk/core/include/stackchan/i18n.hpp) and [`localization.cpp`](../../components/expression/localization.cpp):

- `MessageBuffer<N>` must have `16 <= N <= 1024` bytes. The same buffer carries both the request payload and the formatted UTF-8 result; if `N` is too small, `localize` returns `SC_LIMIT`.
- Up to **8** `LocalizationValue` arguments per call (string `Text` or numeric `double`).
- Placeholders use `{name}` where `name` starts with an ASCII letter (`A-Z`, `a-z`) followed by ASCII letters, digits, or `_`. Unmatched placeholders remain literal.
- Prefix MOD-owned keys (for example `weather.*` or `podcast.*`) to avoid colliding with host keys.
- `ctx.i18n.locale()` reads the active `Locale`. `ctx.i18n.setLocalizationLanguage(code)` updates the active locale immediately in RAM (to persist across reboots, save the setting through [`preferences.hpp`](../../../../sdk/core/include/stackchan/preferences.hpp) under `ui`/`language`, as the default behavior settings screen does).

## Rendering Surfaces, Fonts, and Limitations

String resolution returns arbitrary UTF-8, but visible output depends on the bitmap font used by each UI surface:

| UI Surface | Font Source | Missing-Glyph Behavior / Limitation |
| --- | --- | --- |
| Speech balloons (`showBalloon`, `showBalloonLines`) | `k8x12` in `balloon.bin` ([`balloon.cpp`](../../components/expression/balloon.cpp)) | Unmapped code points render as `?` |
| Drawer items, Mini-App launcher, `setView`, and widgets | `k8x12`, then `drawer_font.bin` (14 px subset of Noto Sans CJK SC 2.004 Regular; settings widgets also check `settings_font.bin`) ([`drawer_glyph.hpp`](../../components/expression/drawer_glyph.hpp), [`stackchan_widget_font.hpp`](../../main/stackchan_widget_font.hpp)) | Unmapped code points render as `?` |
| `MiniAppCanvas::label` | ASCII 32–126 glyphs from `drawer_font.bin` ([`mini_canvas.cpp`](../../components/expression/mini_canvas.cpp)) | **ASCII only**; non-ASCII text returns `SC_INVALID` |

Key limitations compared to Moddable JS:

- **No custom font bundling in `.scmod`**: A C++ MOD cannot bundle custom TTF/bitmap font resources. Characters absent from the host's built-in bitmap fonts render as `?`.
- **No automatic UI re-translation**: Drawer labels, registered Mini-App titles, widget labels, and displayed balloons store concrete strings. After calling `setLocalizationLanguage(...)`, rebuild or update visible labels explicitly.
- **Japanese/Chinese in Mini-Apps**: Because `MiniAppCanvas::label` accepts ASCII only, use `ctx.ui.miniApps.openWidgets(...)`, `ctx.ui.miniApps.setView(...)`, or pre-rendered `MiniAppSprite` bitmaps when displaying CJK text.

## Adding Host UI Strings

Host UI strings live in [`firmware/ports/esp_idf/components/expression/host_messages.inc`](../../components/expression/host_messages.inc):

```cpp
{"example.greeting",{"こんにちは","Hello","你好"}},
```

- **Keep entries strictly sorted in ascending ASCII key order.** [`localization.cpp`](../../components/expression/localization.cpp) looks up host keys with `std::lower_bound`, so an out-of-order entry will not be found.
- Provide all three locales (`ja`, `en`, `zh-CN`) and keep `{name}` placeholder names identical across locales.
- Verify that every new CJK character is covered by `balloon.bin` / `drawer_font.bin` / `settings_font.bin`, or update the host font assets if needed.

## Verification

1. **Before** installing `media.scmod`, select the target language (`ja`, `en`, or `zh-CN`) in the default MOD's settings screen so it is saved to NVS (`ui`/`language`). Because `media_player` has no language setting UI of its own, save each locale via the default MOD before testing it.
2. Build your MOD (or [`media_player`](../../../../packages/examples/media_player/mod.cpp)) and install it:
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/media_player/mod.cpp --std c++20 -o media.scmod
   python3 ports/esp_idf/tools/mod.py install media.scmod --port PORT
   ```
3. Confirm placeholder substitution (`{value}`, `{percent}`, etc.) and check visually on CoreS3 that no characters fall back to `?`.

> [!NOTE]
> Calling `ctx.i18n.setLocalizationLanguage(...)` alone in a separate test MOD updates the active locale only in RAM and does not persist across reboots or `mod.py install`. To keep a language setting when switching MODs, save `ui`/`language` to NVS via the default MOD's settings or [`preferences.hpp`](../../../../sdk/core/include/stackchan/preferences.hpp) (RAM-only switching applies only within that same running test MOD).
