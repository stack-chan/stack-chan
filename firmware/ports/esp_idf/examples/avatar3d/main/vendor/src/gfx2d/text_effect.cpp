// Text outlines and shadows (setTextOutline(), setTextShadow()).
//
// The coverage of a glyph F (0 .. 255) is dilated by the outline's shape:
// U = the maximum of F over the shape around a pixel (U = F without an
// outline). The outline is U where F is not full, the shadow is U shifted by
// the shadow's offset where U is not full; each is painted in its color with
// that value as coverage, so a pixel of a 1-bit glyph is written once, by
// its glyph, its outline or its shadow. Rows are computed one at a time from
// the rows of the glyph around them, so a band of the target (a strip)
// computes only the rows it shows. A 1-bit glyph (a GFXfont, an LVGL font
// of 1 bit per pixel) up to 64 pixels wide with its margins takes its rows
// as 64-bit masks (dilated by ORs of shifts) and paints them through
// drawMask(), the way its glyph is drawn. Under a SCALE or AFFINE transform the
// effect is expanded into the scratch memory and drawn like an LVGL glyph
// (drawAlpha8()), in the glyph's pixels; without the room, or for a glyph
// too wide for the row buffers, the glyph itself is drawn at every offset of
// the shape instead (the same pixels with opaque colors).

#include <algorithm>
#include <cstring>

#include "arch.hpp"
#include "internal.hpp"

namespace shapoco::gfx2d::detail {

void GlyphCoverage::row(int j, uint8_t *out) const {
  if (expanded) {
    std::memcpy(out, expanded + (size_t)j * (size_t)w, (size_t)w);
  } else if (lv) {
    lvfont::coverageRow(*lv, j, out);
  } else {
    uint32_t bi = mask.base + (uint32_t)j * mask.stride;
    for (int i = 0; i < w; i++, bi++) out[i] = arch::loadBit(mask.bits, bi) ? 255 : 0;
  }
}

#if SHAPOGFX2D_TEXT_EFFECT

namespace {

// Pixels of a row the effect is computed in at most: the glyph and the
// margins of the outline and the shadow on both sides
constexpr int ROW_MAX = 128;
constexpr int OUTLINE_MAX = 3, SHADOW_MAX = 4;

// The shape's half width on the row dy away from the center
int halfWidth(OutlineShape shape, int r, int dy) {
  const int ady = dy < 0 ? -dy : dy;
  switch (shape) {
    case OutlineShape::SQUARE: return r;
    case OutlineShape::CROSS: return r - ady;
    default: {
      int k = 0;
      while ((k + 1) * (k + 1) + ady * ady <= r * r) k++;
      return k;
    }
  }
}

struct Effect {
  const GlyphCoverage &cov;
  int r;               // outline width, 0 without one
  OutlineShape shape;
  int sx, sy;          // shadow offset (0 for the outline)
  int pad;             // columns left of the glyph's column 0
  int width;           // of a row: cov.w + 2 * pad

  // Row Y of the glyph, zero outside it
  void glyphRow(int y, uint8_t *f) const {
    if (y < 0 || y >= cov.h) {
      std::memset(f, 0, (size_t)cov.w);
    } else {
      cov.row(y, f);
    }
  }

  // Row Y of U into out (width bytes, column 0 = glyph column -pad)
  void dilatedRow(int y, uint8_t *out) const {
    std::memset(out, 0, (size_t)width);
    uint8_t f[ROW_MAX];
    for (int dy = -r; dy <= r; dy++) {
      const int yy = y + dy;
      if (yy < 0 || yy >= cov.h) continue;
      cov.row(yy, f);
      const int hw = halfWidth(shape, r, dy);
      for (int x = 0; x < cov.w; x++) {
        const uint8_t v = f[x];
        if (v == 0) continue;
        uint8_t *o = out + pad + x;
        for (int k = -hw; k <= hw; k++) {
          if (o[k] < v) o[k] = v;
        }
      }
    }
  }

  // Row Y of the outline (shadow false) or of the shadow
  void layerRow(int y, bool shadow, uint8_t *out) const {
    if (!shadow) {
      dilatedRow(y, out);
      uint8_t f[ROW_MAX];
      glyphRow(y, f);
      for (int x = 0; x < cov.w; x++) {
        if (f[x] == 255) out[pad + x] = 0;
      }
      return;
    }
    uint8_t here[ROW_MAX], from[ROW_MAX];
    dilatedRow(y, here);
    dilatedRow(y - sy, from);
    for (int i = 0; i < width; i++) {
      const int j = i - sx;
      out[i] = here[i] == 255 || j < 0 || j >= width ? 0 : from[j];
    }
  }
};

// Rows of the effect of a 1-bit glyph computed at a time
constexpr int CHUNK = 32;

}  // namespace

void G2Impl::drawGlyphEffect(Graphics2D &g, const GlyphCoverage &cov, int x,
                             int y, TextLayer layer, GlyphFallback fallback,
                             void *ctx) {
  const TextState &t = g.state_.text;
  const bool shadow = layer == TextLayer::SHADOW;
  const Color color = shadow ? t.shadow : t.outline;
  if (!g.hasTarget() || colorA(color) == 0 || cov.w <= 0 || cov.h <= 0) return;
  const int r = colorA(t.outline) != 0 ? std::clamp((int)t.outlineWidth, 1, OUTLINE_MAX) : 0;
  const int sx = shadow ? std::clamp((int)t.shadowX, -SHADOW_MAX, SHADOW_MAX) : 0;
  const int sy = shadow ? std::clamp((int)t.shadowY, -SHADOW_MAX, SHADOW_MAX) : 0;
  const int pad = r + (sx < 0 ? -sx : sx);
  const Effect e = {cov, r, t.outlineShape, sx, sy, pad, cov.w + 2 * pad};
  // The rows the effect may touch, in the glyph's rows
  const int y0 = -r + sy, y1 = cov.h + r + sy;
  const WriteMode mode = g.blendMode() == BlendMode::ADD ? WriteMode::ADD : WriteMode::ALPHA;
  const uint32_t op64 = alpha255To64((uint32_t)g.opacity());
  const bool transformed = TRANSFORM && g.kind_ > TransformKind::TRANSLATE;

  if (e.width <= ROW_MAX && !transformed) {
    const Rect clip = g.clipRect();
    const int tx = x + g.ox_ - pad, ty = y + g.oy_;  // of column 0, glyph row 0
    const int r0 = std::max(y0, clip.y - ty), r1 = std::min(y1, clip.bottom() - ty);
    const int c0 = std::max(0, clip.x - tx), c1 = std::min(e.width, clip.right() - tx);
    if (r0 >= r1 || c0 >= c1) return;
    if (cov.mask.bits && e.width <= 64) {
      Paint p;
      if (!makePaint(g, color, p)) return;
      int hws[2 * OUTLINE_MAX + 1];
      for (int dy = -r; dy <= r; dy++) hws[dy + r] = halfWidth(t.outlineShape, r, dy);
      const int ay = sy < 0 ? -sy : sy;
      // CHUNK rows at a time: the glyph's rows they need (lo .. hi - 1) as
      // 64-bit rows whose MSB is column 0 of the effect, so the bytes of a
      // row, high first, are a mask; the effect's rows as one mask, drawn in
      // one call
      uint64_t f[CHUNK + 2 * (OUTLINE_MAX + SHADOW_MAX)];
      uint8_t bytes[CHUNK * 8];
      for (int q0 = r0; q0 < r1; q0 += CHUNK) {
        const int q1 = std::min(r1, q0 + CHUNK);
        const int lo = std::max(0, q0 - r - ay), hi = std::min(cov.h, q1 + r + ay);
        for (int j = lo; j < hi; j++) {
          uint64_t v = 0;
          const uint32_t bi = cov.mask.base + (uint32_t)j * cov.mask.stride;
          for (int c = 0; c < cov.w; c += 8) {
            const int n = std::min(8, cov.w - c);
            v |= (uint64_t)arch::loadBits(cov.mask.bits, bi + (uint32_t)c, (unsigned)n) << (64 - pad - c - n);
          }
          f[j - lo] = v;
        }
        auto glyph = [&](int j) -> uint64_t { return j < lo || j >= hi ? 0 : f[j - lo]; };
        auto dilated = [&](int j) -> uint64_t {
          uint64_t u = 0;
          for (int dy = -r; dy <= r; dy++) {
            const uint64_t v = glyph(j + dy);
            if (!v) continue;
            u |= v;
            for (int k = 1; k <= hws[dy + r]; k++) u |= (v << k) | (v >> k);
          }
          return u;
        };
        // The first and last rows with bits (rows above the glyph are negative)
        int first = q1, last = q0 - 1;
        for (int j = q0; j < q1; j++) {
          uint64_t bits;
          if (shadow) {
            const uint64_t from = dilated(j - sy);
            bits = (sx >= 0 ? from >> sx : from << -sx) & ~dilated(j);
          } else {
            bits = dilated(j) & ~glyph(j);
          }
          uint8_t *row = bytes + (j - q0) * 8;
          for (int k = 0; k < 8; k++) row[k] = (uint8_t)(bits >> (56 - 8 * k));
          if (bits) {
            if (first == q1) first = j;
            last = j;
          }
        }
        if (first > last) continue;
        const MaskSource m = {bytes, (uint32_t)(first - q0) * 64u, 64};
        drawMask(g, m, Rect{0, 0, e.width, last - first + 1}, x - pad, y + first, &p, nullptr);
      }
      return;
    }
    uint8_t row[ROW_MAX];
    for (int j = r0; j < r1; j++) {
      e.layerRow(j, shadow, row);
      paintAlphaRow(g.target_, ty + j, tx + c0, c1 - c0, row + c0, color, mode, op64);
    }
    return;
  }
  if (e.width <= ROW_MAX) {
    // In the glyph's pixels, inside a transparent border for the bilinear
    // samples at the edges
    const int w = e.width + 2, h = y1 - y0 + 2;
    ScratchMark mark(g);
    uint8_t *buf = (uint8_t *)scratchAlloc(g, (size_t)w * (size_t)h);
    if (buf) {
      std::memset(buf, 0, (size_t)w * (size_t)h);
      for (int j = y0; j < y1; j++) e.layerRow(j, shadow, buf + (size_t)(j - y0 + 1) * w + 1);
      drawAlpha8(g, buf, w, h, x - pad - 1, y + y0 - 1, color, wantsAntialias(g), mode, op64);
      return;
    }
  }
  // The glyph at every offset of the shape
  const int rr = r;
  for (int dy = -rr; dy <= rr; dy++) {
    const int hw = halfWidth(t.outlineShape, rr, dy);
    for (int dx = -hw; dx <= hw; dx++) {
      if (!shadow && dx == 0 && dy == 0) continue;
      fallback(ctx, color, dx + sx, dy + sy);
    }
  }
}

#else  // !SHAPOGFX2D_TEXT_EFFECT

void G2Impl::drawGlyphEffect(Graphics2D &, const GlyphCoverage &, int, int, TextLayer, GlyphFallback, void *) {}

#endif

}  // namespace shapoco::gfx2d::detail
