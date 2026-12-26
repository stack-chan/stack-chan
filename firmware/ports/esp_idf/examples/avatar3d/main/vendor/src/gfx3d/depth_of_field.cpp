// Graphics3D: depth of field from the depth output of render()
// (depthOfField(), a post-process of the application's).
//
// Two layers: the region with its margins brought down to half the
// resolution (the first pixel of each 2 x 2) and box-blurred there by
// running sums (horizontally into the same rows, vertically into the rows the
// sums have left behind), then each pixel blended in place from its own color
// towards the blurred one by the weight of its depth. Colors are summed
// "spread": RGB565 as 0x07E0F81F of a 32-bit word (G in the upper half),
// which leaves 5 bits of room above each field, enough for sums of up to 32
// pixels. The usual size, a box of 4, has a path of its own (dofRegion4()).

#include <algorithm>
#include <cmath>

#include "shapoco/gfx3d/gfx3d.hpp"

namespace shapoco::gfx3d {

namespace {

constexpr uint32_t SPREAD_MASK = 0x07E0F81Fu;
constexpr uint32_t SPREAD_ONE = 0x00200801u;  // 1 in each field

inline uint32_t spread(uint32_t p) { return (p | (p << 16)) & SPREAD_MASK; }
inline uint16_t unspread(uint32_t s) { return (uint16_t)(s | (s >> 16)); }

// A sum of 2^shift spread colors, divided (rounded)
inline uint32_t average(uint32_t sum, int shift) {
  return ((sum + (SPREAD_ONE << shift >> 1)) >> shift) & SPREAD_MASK;
}

template <PixelFormat F>
inline uint16_t load(const uint16_t *p) {
  if constexpr (F == PixelFormat::RGB565_SWAPPED) return gfx2d::bswap16(*p);
  return *p;
}
template <PixelFormat F>
inline uint16_t toFormat(uint16_t c) {
  if constexpr (F == PixelFormat::RGB565_SWAPPED) return gfx2d::bswap16(c);
  return c;
}

struct Layout {
  int n;         // the box, half-resolution pixels
  int size;      // log2 n
  int margin;    // full rows above and below: n
  int hw, hh;    // the half-resolution image of the region and its margins
};

Layout layoutOf(const DepthOfField &dof, int w, int h) {
  Layout l;
  l.size = std::max(1, std::min(3, dof.size));
  l.n = 1 << l.size;
  l.margin = l.n;
  l.hw = (w + 1) / 2;
  l.hh = (h + 2 * l.margin + 1) / 2;
  return l;
}

template <PixelFormat F>
void dofRegion(const DepthOfField &dof, const Layout &l, uint16_t *const *rows, int x0, int w,
               int h, const uint16_t *depth, int depthStride, void *work) {
  const int n = l.n, half = n / 2, hw = l.hw, hh = l.hh;
  // Row b of `img` holds half-resolution row b - 1 (row 0 is spare, for the
  // first row of the vertical sums)
  uint16_t *const img = (uint16_t *)work;
  uint32_t *const tmp =
      (uint32_t *)((uint8_t *)work + (((size_t)(hh + 1) * hw * 2 + 3) & ~(size_t)3));

  // Down to half the resolution (the first pixel of each 2 x 2: the box
  // smooths what that misses), blurred along each row by a box of n:
  // columns -half .. half - 1, the region's edges repeated (tmp[half + j]
  // holds column j, with half columns either side). Rows i1 + half on are
  // not read below (dof.readRows()).
  const int i0 = l.margin / 2, i1 = (l.margin + h - 1) / 2;
  for (int i = 0; i < i1 + half; i++) {
    const uint16_t *r = rows[2 * i] + x0;
    uint32_t *t = tmp + half;
    for (int j = 0; j < hw; j++) t[j] = spread(load<F>(r + 2 * j));
    for (int k = 1; k <= half; k++) t[-k] = t[0], t[hw - 1 + k] = t[hw - 1];
    uint32_t sum = 0;
    for (int k = -half; k < half; k++) sum += t[k];
    uint16_t *out = img + (size_t)(i + 1) * hw;
    const uint32_t *add = t + half, *sub = t - half;
    for (int j = 0; j < hw; j++) {
      out[j] = unspread(average(sum, l.size));
      sum += add[j] - sub[j];
    }
  }

  // Down the columns by a box of n: rows -half .. half - 1, which the
  // margins hold. Half-resolution rows i0..i1 cover the region; the sum of
  // row i goes to img row i - half, whose own row (i - half - 1) the sum
  // has just let go
  uint32_t *const acc = tmp;
  auto row = [&](int i) { return img + (size_t)(i + 1) * hw; };
  for (int j = 0; j < hw; j++) {
    uint32_t s = 0;
    for (int k = -half; k < half; k++) s += spread(row(i0 + k)[j]);
    acc[j] = s;
  }
  {
    uint16_t *out = img + (size_t)(i0 - half) * hw;
    for (int j = 0; j < hw; j++) out[j] = unspread(average(acc[j], l.size));
  }
  for (int i = i0 + 1; i <= i1; i++) {
    const uint16_t *add = row(i + half - 1);
    uint16_t *sub = row(i - half - 1);  // (img row i - half)
    for (int j = 0; j < hw; j++) {
      const uint32_t s = acc[j] + spread(add[j]) - spread(sub[j]);
      acc[j] = s;
      sub[j] = unspread(average(s, l.size));
    }
  }

  // Each pixel: its own color towards the blurred one by its depth, two at
  // a time (they share the blurred pixel); those in focus are left alone
  const uint8_t *const lut = dof.weights;
  constexpr int SH = DepthOfField::LUT_SHIFT;
  for (int y = 0; y < h; y++) {
    uint16_t *d = rows[y + l.margin] + x0;
    const uint16_t *z = depth + (ptrdiff_t)y * depthStride;
    const uint16_t *blur = img + (size_t)((y + l.margin) / 2 - half) * hw;
    auto put = [&](int x, uint32_t a, uint16_t b) {
      d[x] = a >= 64 ? toFormat<F>(b) : toFormat<F>(gfx2d::blendAlphaRgb565<6>(load<F>(d + x), b, a));
    };
    for (int x = 0; x < w; x += 2) {
      const uint32_t a0 = lut[z[x] >> SH];
      const uint32_t a1 = x + 1 < w ? lut[z[x + 1] >> SH] : 0;
      if ((a0 | a1) == 0) continue;
      const uint16_t b = blur[x >> 1];
      if (a0) put(x, a0, b);
      if (a1) put(x + 1, a1, b);
    }
  }
}

// Two rows of the region (one: PAIR false) towards the mean of the four rows
// of `ring`, each hw = (w + 1) / 2 spread colors
template <PixelFormat F, bool PAIR>
void blendRows(const DepthOfField &dof, const uint32_t *ring, int w, uint16_t *d0, uint16_t *d1,
               const uint16_t *z0, const uint16_t *z1) {
  const int hw = (w + 1) / 2;
  const uint32_t *const p = ring, *const q = p + hw, *const u = q + hw, *const v = u + hw;
  const uint8_t *const lut = dof.weights;
  constexpr int SH = DepthOfField::LUT_SHIFT;
  // The pixels of half-resolution column j by their weights
  auto blend = [&](int j, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    if ((a | b | c | d) == 0) return;
    const uint16_t s = unspread(average(p[j] + q[j] + u[j] + v[j], 2));
    uint16_t *const e0 = d0 + 2 * j, *const e1 = d1 + 2 * j;
    if ((a & b & c & d) >= 64) {
      e0[0] = e0[1] = e1[0] = e1[1] = toFormat<F>(s);
      return;
    }
    // (blendAlphaRgb565<6>() with one product per part: own x 64 + (s - own) x k)
    const uint32_t sRb = s & 0xF81Fu, sG = s & 0x07E0u;
    auto put = [&](uint16_t &t, uint32_t k) {
      const uint32_t own = load<F>(&t), rb = own & 0xF81Fu, g = own & 0x07E0u;
      t = toFormat<F>((uint16_t)((((rb << 6) + (sRb - rb) * k) >> 6 & 0xF81Fu) |
                                 (((g << 6) + (sG - g) * k) >> 6 & 0x07E0u)));
    };
    if (a) put(e0[0], a);
    if (b) put(e0[1], b);
    if (c) put(e1[0], c);
    if (d) put(e1[1], d);
  };
  for (int j = 0; j < w / 2; j++) {
    const uint16_t *const y0 = z0 + 2 * j, *const y1 = z1 + 2 * j;
    blend(j, lut[y0[0] >> SH], lut[y0[1] >> SH], PAIR ? lut[y1[0] >> SH] : 0, PAIR ? lut[y1[1] >> SH] : 0);
  }
  if (w & 1) blend(hw - 1, lut[z0[w - 1] >> SH], 0, PAIR ? lut[z1[w - 1] >> SH] : 0, 0);
}

// The box of n = 4 (size 2), the same picture as dofRegion() makes. The sums
// are short enough to add up anew, so only the four half-resolution rows under
// the box are held (a ring, in the spread form they are summed in), each made
// just before the first pixels that need it. Two rows of the region are
// blended at once: the four pixels of a blurred one share its color.
template <PixelFormat F>
void dofRegion4(const DepthOfField &dof, uint16_t *const *rows, int x0, int w,
                int h, const uint16_t *depth, int depthStride, void *work) {
  constexpr int MARGIN = 4;
  const int hw = (w + 1) / 2;
  uint32_t *const ring = (uint32_t *)work;

  // Half-resolution row i, blurred along the row: columns j - 2 .. j + 1,
  // the edges repeated
  auto makeRow = [&](int i) {
    const uint16_t *r = rows[2 * i] + x0;
    uint32_t *out = ring + (size_t)(i & 3) * hw;
    uint32_t a = spread(load<F>(r)), b = a, c = a;
    for (int j = 0; j < hw - 1; j++) {
      const uint32_t d = spread(load<F>(r + 2 * j + 2));
      out[j] = average(a + b + c + d, 2);
      a = b, b = c, c = d;
    }
    out[hw - 1] = average(a + b + c + c, 2);
  };
  for (int i = 0; i < 3; i++) makeRow(i);

  for (int y = 0; y < h; y += 2) {
    // The lowest row of the box is row y + 2 of the region (or a margin's),
    // not blended yet
    makeRow(y / 2 + 3);
    uint16_t *const d0 = rows[y + MARGIN] + x0;
    const uint16_t *const z0 = depth + (ptrdiff_t)y * depthStride;
    if (y + 1 < h) {
      blendRows<F, true>(dof, ring, w, d0, rows[y + 1 + MARGIN] + x0, z0, z0 + depthStride);
    } else {
      blendRows<F, false>(dof, ring, w, d0, d0, z0, z0);
    }
  }
}

template <PixelFormat F>
void dofAnySize(const DepthOfField &dof, const Layout &l, uint16_t *const *rows, int x0, int w,
                int h, const uint16_t *depth, int depthStride, void *work) {
  if (l.size == 2) {
    dofRegion4<F>(dof, rows, x0, w, h, depth, depthStride, work);
  } else {
    dofRegion<F>(dof, l, rows, x0, w, h, depth, depthStride, work);
  }
}

}  // namespace

void DepthOfField::prepare() {
  const float a = aperture < 0.0f ? 0.0f : aperture;
  const float inv = scale > 0.0f ? 1.0f / scale : 1.0f;
  for (int i = 0; i < LUT_SIZE; i++) {
    // (the middle of the depths of the entry)
    const float d = ((float)(i << LUT_SHIFT) + (float)(1 << LUT_SHIFT) * 0.5f) * inv;
    const float wgt = std::min(1.0f, std::max(0.0f, a * (std::fabs(d - focus) / d - zone)));
    weights[i] = (uint8_t)(wgt * 64.0f + 0.5f);
  }
}

size_t DepthOfField::workBytes(int w, int h) const {
  if (w <= 0 || h <= 0) return 0;
  const Layout l = layoutOf(*this, w, h);
  if (l.size == 2) return (size_t)l.hw * 4 * 4;  // (dofRegion4())
  return (((size_t)(l.hh + 1) * l.hw * 2 + 3) & ~(size_t)3) + (size_t)(l.hw + l.n) * 4;
}

void depthOfField(const DepthOfField &dof, PixelFormat format,
                  uint16_t *const *rows, int x, int w, int h,
                  const uint16_t *depth, int stride, void *work) {
  if (!rows || !depth || !work || w <= 0 || h <= 0 || x < 0) return;
  const Layout l = layoutOf(dof, w, h);
  switch (format) {
#if SHAPOGFX_FORMAT_RGB565
    case PixelFormat::RGB565:
      dofAnySize<PixelFormat::RGB565>(dof, l, rows, x, w, h, depth, stride, work);
      break;
#endif
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case PixelFormat::RGB565_SWAPPED:
      dofAnySize<PixelFormat::RGB565_SWAPPED>(dof, l, rows, x, w, h, depth, stride, work);
      break;
#endif
    default: break;
  }
}

}  // namespace shapoco::gfx3d
