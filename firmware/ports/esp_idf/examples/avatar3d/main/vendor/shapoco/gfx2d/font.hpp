#ifndef SHAPOGFX2D_FONT_HPP
#define SHAPOGFX2D_FONT_HPP

// A reference to a bitmap font of either kind the text calls accept: an
// Adafruit GFXfont (gfxfont.h) or an LVGL font (lvfont.h, the output of
// lv_font_conv). Built implicitly from a pointer to either, so that
// setFont(&someFont) and vg::Text{..., &someFont, ...} take both.

#include <cstddef>
#include <cstdint>

#include "shapoco/gfx2d/gfxfont.h"
#include "shapoco/gfx2d/lvfont.h"

namespace shapoco::gfx2d {

enum class FontKind : uint8_t {
  NONE,  // no font
  GFX,   // const GFXfont *
  LVGL,  // const lv_font_t *
};

struct Font {
  const void *data = nullptr;
  FontKind kind = FontKind::NONE;

  constexpr Font() = default;
  constexpr Font(std::nullptr_t) {}
  constexpr Font(const GFXfont *f)
      : data(f), kind(f ? FontKind::GFX : FontKind::NONE) {}
  constexpr Font(const lv_font_t *f)
      : data(f), kind(f ? FontKind::LVGL : FontKind::NONE) {}

  // The font as its kind, nullptr for another kind
  const GFXfont *gfx() const {
    return kind == FontKind::GFX ? (const GFXfont *)data : nullptr;
  }
  const lv_font_t *lvgl() const {
    return kind == FontKind::LVGL ? (const lv_font_t *)data : nullptr;
  }
  constexpr explicit operator bool() const { return kind != FontKind::NONE; }

  friend constexpr bool operator==(Font a, Font b) {
    return a.kind == b.kind && (a.kind == FontKind::NONE || a.data == b.data);
  }
  friend constexpr bool operator!=(Font a, Font b) { return !(a == b); }
};

}  // namespace shapoco::gfx2d

#endif  // SHAPOGFX2D_FONT_HPP
