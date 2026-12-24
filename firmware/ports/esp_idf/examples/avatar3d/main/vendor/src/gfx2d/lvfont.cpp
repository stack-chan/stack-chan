// LVGL fonts (lvfont.h): glyph lookup through the character maps and the
// fallback chain, kerning, and the glyphs as 8-bit coverage, read from the
// bit stream a row at a time or expanded into the scratch memory of the
// arena (compressed fonts, and every glyph under a transform). The RLE
// decoder is a port of lv_font_fmt_txt.c of LVGL (MIT license, see LICENSE).

#include <cstring>

#include "arch.hpp"
#include "internal.hpp"

namespace shapoco::gfx2d::detail {

#if SHAPOGFX2D_LVGL_FONT

namespace lvfont {

namespace {

inline const lv_font_fmt_txt_dsc_t *dscOf(const lv_font_t *f) {
  return (const lv_font_fmt_txt_dsc_t *)f->dsc;
}

inline bool isCompressed(const lv_font_fmt_txt_dsc_t *d) {
  return d->bitmap_format != LV_FONT_FMT_TXT_PLAIN;
}

// Glyph id of a code point in one font, 0 if none (get_glyph_dsc_id of LVGL)
uint32_t glyphId(const lv_font_fmt_txt_dsc_t *d, uint32_t code) {
  if (code == 0) return 0;
  for (uint32_t i = 0; i < d->cmap_num; i++) {
    const lv_font_fmt_txt_cmap_t &c = d->cmaps[i];
    const uint32_t rcp = code - c.range_start;
    if (rcp >= c.range_length) continue;
    switch (c.type) {
      case LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY:
        return c.glyph_id_start + rcp;
      case LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL: {
        // (0 past the first entry marks a missing character)
        const uint8_t ofs = ((const uint8_t *)c.glyph_id_ofs_list)[rcp];
        if (ofs == 0 && rcp != 0) return 0;
        return c.glyph_id_start + ofs;
      }
      case LV_FONT_FMT_TXT_CMAP_SPARSE_TINY:
      case LV_FONT_FMT_TXT_CMAP_SPARSE_FULL: {
        // Binary search of the relative code point
        const uint16_t key = (uint16_t)rcp;
        int lo = 0, hi = (int)c.list_length - 1;
        while (lo <= hi) {
          const int mid = (lo + hi) >> 1;
          const uint16_t v = c.unicode_list[mid];
          if (v == key) {
            if (c.type == LV_FONT_FMT_TXT_CMAP_SPARSE_TINY)
              return c.glyph_id_start + (uint32_t)mid;
            return c.glyph_id_start +
                   ((const uint16_t *)c.glyph_id_ofs_list)[mid];
          }
          if (v < key)
            lo = mid + 1;
          else
            hi = mid - 1;
        }
        return 0;
      }
    }
    return 0;
  }
  return 0;
}

// Kern value (in the font's units, to be scaled by kern_scale) of a pair
int kernValue(const lv_font_fmt_txt_dsc_t *d, uint32_t left, uint32_t right) {
  if (d->kern_classes) {
    const lv_font_fmt_txt_kern_classes_t *k =
        (const lv_font_fmt_txt_kern_classes_t *)d->kern_dsc;
    const unsigned lc = k->left_class_mapping[left];
    const unsigned rc = k->right_class_mapping[right];
    if (lc == 0 || rc == 0) return 0;
    return k->class_pair_values[(lc - 1) * k->right_class_cnt + (rc - 1)];
  }
  const lv_font_fmt_txt_kern_pair_t *k =
      (const lv_font_fmt_txt_kern_pair_t *)d->kern_dsc;
  // The pairs are sorted by left id, then right id
  int lo = 0, hi = (int)k->pair_cnt - 1;
  if (k->glyph_ids_size == 0) {
    const uint8_t *ids = (const uint8_t *)k->glyph_ids;
    while (lo <= hi) {
      const int mid = (lo + hi) >> 1;
      const int dl = (int)ids[mid * 2] - (int)left;
      const int c = dl != 0 ? dl : (int)ids[mid * 2 + 1] - (int)right;
      if (c == 0) return k->values[mid];
      if (c < 0)
        lo = mid + 1;
      else
        hi = mid - 1;
    }
  } else if (k->glyph_ids_size == 1) {
    const uint16_t *ids = (const uint16_t *)k->glyph_ids;
    while (lo <= hi) {
      const int mid = (lo + hi) >> 1;
      const int dl = (int)ids[mid * 2] - (int)left;
      const int c = dl != 0 ? dl : (int)ids[mid * 2 + 1] - (int)right;
      if (c == 0) return k->values[mid];
      if (c < 0)
        lo = mid + 1;
      else
        hi = mid - 1;
    }
  }
  return 0;
}

// Number of entries of glyph_dsc, from the character maps (it is not stored)
uint32_t glyphCount(const lv_font_fmt_txt_dsc_t *d) {
  uint32_t n = 1;
  for (uint32_t i = 0; i < d->cmap_num; i++) {
    const lv_font_fmt_txt_cmap_t &c = d->cmaps[i];
    uint32_t end = c.glyph_id_start;
    switch (c.type) {
      case LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY:
        end += c.range_length;
        break;
      case LV_FONT_FMT_TXT_CMAP_SPARSE_TINY:
        end += c.list_length;
        break;
      case LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL: {
        const uint8_t *ofs = (const uint8_t *)c.glyph_id_ofs_list;
        uint32_t m = 0;
        for (uint32_t j = 0; j < c.range_length; j++) m = std::max<uint32_t>(m, ofs[j]);
        end += m + 1;
        break;
      }
      case LV_FONT_FMT_TXT_CMAP_SPARSE_FULL: {
        const uint16_t *ofs = (const uint16_t *)c.glyph_id_ofs_list;
        uint32_t m = 0;
        for (uint32_t j = 0; j < c.list_length; j++) m = std::max<uint32_t>(m, ofs[j]);
        end += m + 1;
        break;
      }
    }
    n = std::max(n, end);
  }
  return n;
}

// The coverage of a pixel value at bpp bits
const uint8_t OPA3[8] = {0, 36, 73, 109, 146, 182, 218, 255};
inline uint8_t level(unsigned bpp, uint32_t v) {
  switch (bpp) {
    case 1: return v ? 255 : 0;
    case 2: return (uint8_t)(v * 85u);
    case 3: return OPA3[v & 7u];
    case 4: return (uint8_t)(v * 17u);
    default: return (uint8_t)v;
  }
}

// Bits of a row of a plain glyph's bitmap
inline uint32_t rowBits(const Glyph &gl) {
  const uint32_t bits = (uint32_t)gl.g->box_w * gl.dsc->bpp;
  if (gl.dsc->stride == 0) return bits;
  uint32_t bytes = (bits + 7u) >> 3;
  bytes = (bytes + gl.dsc->stride - 1u) / gl.dsc->stride * gl.dsc->stride;
  return bytes * 8u;
}

// Row j of a plain glyph as coverage, box_w bytes
void expandRow(const Glyph &gl, int j, uint8_t *out) {
  const unsigned bpp = gl.dsc->bpp;
  const uint8_t *bits = gl.dsc->glyph_bitmap;
  uint32_t bi = (uint32_t)gl.g->bitmap_index * 8u + (uint32_t)j * rowBits(gl);
  const int w = gl.g->box_w;
  if (bpp == 8) {
    const uint8_t *row = bits + (bi >> 3);
    for (int i = 0; i < w; i++) out[i] = row[i];
    return;
  }
  for (int i = 0; i < w; i++, bi += bpp)
    out[i] = level(bpp, arch::loadBits(bits, bi, bpp));
}

#if SHAPOGFX2D_LVGL_FONT_COMPRESSED
// The RLE stream of a compressed glyph (rle_next() of LVGL): a pixel value
// of bpp bits; after two equal values, a bit per further repeat (1: again,
// up to 10) and then a 6-bit count of repeats (0: the next value follows)
struct Rle {
  const uint8_t *in;
  uint32_t rdp;
  unsigned bpp;
  uint32_t prev;
  uint32_t count;
  enum : uint8_t { SINGLE, REPEATED, COUNTER } state;

  uint32_t bits(unsigned n) {
    const uint32_t v = arch::loadBits(in, rdp, n);
    rdp += n;
    return v;
  }
  uint32_t value() {
    prev = bits(bpp);
    state = SINGLE;
    return prev;
  }
  uint32_t next() {
    switch (state) {
      case SINGLE: {
        const uint32_t v = bits(bpp);
        if (rdp != bpp && prev == v) {
          count = 0;
          state = REPEATED;
        }
        prev = v;
        return v;
      }
      case REPEATED: {
        const uint32_t again = bits(1);
        count++;
        if (!again) return value();
        if (count == 11) {
          count = bits(6);
          if (count == 0) return value();
          state = COUNTER;
        }
        return prev;
      }
      default: {  // COUNTER
        if (--count == 0) return value();
        return prev;
      }
    }
  }
};

// A compressed glyph as coverage into rows of `stride` bytes
void decompress(const Glyph &gl, uint8_t *out, int stride) {
  const int w = gl.g->box_w, h = gl.g->box_h;
  const unsigned bpp = gl.dsc->bpp;
  const bool prefilter = gl.dsc->bitmap_format == LV_FONT_FMT_TXT_COMPRESSED;
  Rle rle = {gl.dsc->glyph_bitmap + gl.g->bitmap_index, 0, bpp, 0, 0,
             Rle::SINGLE};
  // The values first (a row XORed with the one above with the prefilter),
  // then the coverage in place
  uint8_t *row = out;
  for (int y = 0; y < h; y++, row += stride) {
    for (int x = 0; x < w; x++) row[x] = (uint8_t)rle.next();
    if (prefilter && y > 0)
      for (int x = 0; x < w; x++) row[x] ^= row[x - stride];
  }
  row = out;
  for (int y = 0; y < h; y++, row += stride)
    for (int x = 0; x < w; x++) row[x] = level(bpp, row[x]);
}
#endif

}  // namespace

bool usable(const lv_font_t *font) {
  if (!LVGL_FONT || !font) return false;
  const lv_font_fmt_txt_dsc_t *d = dscOf(font);
  if (!d || !d->glyph_bitmap || !d->glyph_dsc || !d->cmaps || d->cmap_num == 0)
    return false;
  if (font->subpx != LV_FONT_SUBPX_NONE || font->line_height <= 0) return false;
  if (d->bitmap_format > LV_FONT_FMT_TXT_COMPRESSED_NO_PREFILTER) return false;
  if (isCompressed(d)) {
    // (lv_font_conv compresses 2, 3 and 4 bits per pixel)
    if (!LVGL_FONT_COMPRESSED || d->bpp < 2 || d->bpp > 4) return false;
  } else if (d->bpp != 1 && d->bpp != 2 && d->bpp != 4 && d->bpp != 8) {
    return false;
  }
  return true;
}

bool find(const lv_font_t *font, uint32_t code, Glyph &out) {
  for (int depth = 0; font && depth < 8; depth++, font = font->fallback) {
    if (!usable(font)) continue;
    const lv_font_fmt_txt_dsc_t *d = dscOf(font);
    const uint32_t gid = glyphId(d, code);
    if (gid == 0) continue;
    out = {font, d, &d->glyph_dsc[gid], gid};
    return true;
  }
  return false;
}

int advance(const Glyph &gl, uint32_t next) {
  int32_t adv = (int32_t)gl.g->adv_w;  // 8.4
  if (next != 0 && gl.dsc->kern_dsc &&
      gl.font->kerning == LV_FONT_KERNING_NORMAL) {
    const uint32_t gidNext = glyphId(gl.dsc, next);
    if (gidNext != 0) {
      const int32_t kv =
          (kernValue(gl.dsc, gl.gid, gidNext) * (int32_t)gl.dsc->kern_scale) >> 4;
      adv = std::max<int32_t>(0, adv + kv);
    }
  }
  return (adv + 8) >> 4;
}

size_t scratchBytes(const lv_font_t *font) {
  if (!usable(font)) return 0;
  const lv_font_fmt_txt_dsc_t *d = dscOf(font);
  const uint32_t n = glyphCount(d);
  size_t best = 0;
  for (uint32_t i = 1; i < n; i++) {
    const lv_font_fmt_txt_glyph_dsc_t &g = d->glyph_dsc[i];
    if (g.box_w == 0 || g.box_h == 0) continue;
    best = std::max(best, (size_t)(g.box_w + 2) * (size_t)(g.box_h + 2));
  }
  return best;
}

void maxBox(const lv_font_t *font, int &w, int &h) {
  w = h = 0;
  if (!usable(font)) return;
  const lv_font_fmt_txt_dsc_t *d = dscOf(font);
  const uint32_t n = glyphCount(d);
  for (uint32_t i = 1; i < n; i++) {
    w = std::max(w, (int)d->glyph_dsc[i].box_w);
    h = std::max(h, (int)d->glyph_dsc[i].box_h);
  }
}

bool isCompressedGlyph(const Glyph &gl) { return isCompressed(gl.dsc); }

bool maskOf(const Glyph &gl, MaskSource &m) {
  if (isCompressed(gl.dsc) || gl.dsc->bpp != 1) return false;
  m = {gl.dsc->glyph_bitmap, (uint32_t)gl.g->bitmap_index * 8u, rowBits(gl)};
  return true;
}

void coverageRow(const Glyph &gl, int j, uint8_t *out) { expandRow(gl, j, out); }

bool expandGlyph(const Glyph &gl, uint8_t *out, int stride) {
  if (!isCompressed(gl.dsc)) {
    for (int j = 0; j < gl.g->box_h; j++) expandRow(gl, j, out + j * stride);
    return true;
  }
#if SHAPOGFX2D_LVGL_FONT_COMPRESSED
  decompress(gl, out, stride);
  return true;
#else
  return false;
#endif
}

}  // namespace lvfont

// ---------------------------------------------------------------------------

void G2Impl::drawLvGlyph(Graphics2D &g, const lvfont::Glyph &gl, int x, int y,
                         Color fg) {
  if (!g.hasTarget() || colorA(fg) == 0) return;
  const int w = gl.g->box_w, h = gl.g->box_h;
  if (w == 0 || h == 0) return;
  const lv_font_fmt_txt_dsc_t *d = gl.dsc;
  const bool plain = !lvfont::isCompressed(d);
  const bool transformed = TRANSFORM && g.kind_ > TransformKind::TRANSLATE;
  const bool aa = transformed && wantsAntialias(g);
  const Rect box{0, 0, w, h};
  if (plain && d->bpp == 1) {
    // A 1-bit glyph is a mask, like a glyph of a GFXfont
    const MaskSource m = {d->glyph_bitmap, (uint32_t)gl.g->bitmap_index * 8u,
                          lvfont::rowBits(gl)};
    if (aa) {
      drawMaskAA(g, m, box, x, y, fg, Colors::TRANSPARENT);
      return;
    }
    Paint p;
    if (makePaintInline(g, fg, p)) drawMask(g, m, box, x, y, &p, nullptr);
    return;
  }
  const WriteMode mode =
      g.blendMode() == BlendMode::ADD ? WriteMode::ADD : WriteMode::ALPHA;
  const uint32_t op64 = alpha255To64((uint32_t)g.opacity());
  const Rect clip = g.clipRect();
  if (clip.isEmpty()) return;
  if (plain && !transformed) {
    // Straight from the bit stream, a row at a time
    const int tx = x + g.ox_, ty = y + g.oy_;
    const Rect dst = Rect{tx, ty, w, h}.intersect(clip);
    if (dst.isEmpty()) return;
    uint8_t row[256];  // box_w <= 255
    for (int j = dst.y - ty; j < dst.y - ty + dst.height; j++) {
      lvfont::expandRow(gl, j, row);
      paintAlphaRow(g.target_, ty + j, dst.x, dst.width, row + (dst.x - tx), fg,
                    mode, op64);
    }
    return;
  }
  // Expanded into the scratch memory, inside a transparent border (the
  // bilinear samples of the edge pixels reach it); skipped without the room
  const int W = w + 2, H = h + 2;
  ScratchMark mark(g);
  uint8_t *buf = (uint8_t *)scratchAlloc(g, (size_t)W * (size_t)H);
  if (!buf) return;
  std::memset(buf, 0, (size_t)W * (size_t)H);
  if (plain) {
    for (int j = 0; j < h; j++) lvfont::expandRow(gl, j, buf + (j + 1) * W + 1);
  } else {
#if SHAPOGFX2D_LVGL_FONT_COMPRESSED
    lvfont::decompress(gl, buf + W + 1, W);
#else
    return;
#endif
  }
  if (!transformed) {
    const int tx = x + g.ox_, ty = y + g.oy_;
    const Rect dst = Rect{tx, ty, w, h}.intersect(clip);
    if (dst.isEmpty()) return;
    for (int j = dst.y - ty; j < dst.y - ty + dst.height; j++)
      paintAlphaRow(g.target_, ty + j, dst.x, dst.width,
                    buf + (j + 1) * W + 1 + (dst.x - tx), fg, mode, op64);
    return;
  }
  drawAlpha8(g, buf, W, H, x - 1, y - 1, fg, aa, mode, op64);
}

#else  // !SHAPOGFX2D_LVGL_FONT: no LVGL font is usable

namespace lvfont {
bool usable(const lv_font_t *) { return false; }
bool find(const lv_font_t *, uint32_t, Glyph &) { return false; }
int advance(const Glyph &, uint32_t) { return 0; }
size_t scratchBytes(const lv_font_t *) { return 0; }
void maxBox(const lv_font_t *, int &w, int &h) { w = h = 0; }
bool isCompressedGlyph(const Glyph &) { return false; }
bool maskOf(const Glyph &, MaskSource &) { return false; }
void coverageRow(const Glyph &, int, uint8_t *) {}
bool expandGlyph(const Glyph &, uint8_t *, int) { return false; }
}  // namespace lvfont

void G2Impl::drawLvGlyph(Graphics2D &, const lvfont::Glyph &, int, int, Color) {}

#endif

}  // namespace shapoco::gfx2d::detail
