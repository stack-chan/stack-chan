// Graphics2D: per-format row operations, the state (arena, stack, transform,
// blend, color key), pixels, rectangles, lines and text. Ellipses, rounded
// rectangles and polygons are in shapes.cpp, images and masks in images.cpp.

#include "arch.hpp"
#include "internal.hpp"

namespace shapoco::gfx2d {

using namespace detail;

// ---------------------------------------------------------------------------
// Per-format row operations. Each function switches on the format once per
// row (or once per call), never per pixel.

// Paint [x, x + n) of `line`. FILL comes first: it is the path of every
// opaque shape, and a plain fill of the cursor.
template <PixelFormat F>
static void fillSpanT(uint8_t *line, int x, int n, const Paint &p) {
#if SHAPOGFX_PIE
  if constexpr (arch::PIE_565<F>) {
    constexpr bool SWAP = F == PixelFormat::RGB565_SWAPPED;
    uint16_t *d = (uint16_t *)line + x;
    if (p.op == PaintOp::FILL) {
      pie::fillRow(d, n, SWAP ? bswap16((uint16_t)p.native) : (uint16_t)p.native);
      return;
    } else if (n < pie::LANES) {
      // (a short span: the portable loop below)
    } else if (BLEND && p.op == PaintOp::ADD) {
      pie::addConstRow<SWAP>(d, n, p.native);
      return;
    } else {
      pie::blendConstRow<SWAP>(d, n, p.native, p.alpha64);
      return;
    }
  }
#endif
  typename FormatTraits<F>::Cursor cur;
  cur.init(line, x);
  if (p.op == PaintOp::FILL) {
    cur.fill(n, p.native);
    return;
  }
  if (BLEND && p.op == PaintOp::ADD) {
    for (int i = 0; i < n; i++) {
      cur.write(addNative<F>(cur.read(), p.native));
      cur.next();
    }
    return;
  }
  for (int i = 0; i < n; i++) {
    cur.write(blendNative<F>(cur.read(), p.native, p.alpha64));
    cur.next();
  }
}

template <PixelFormat F>
static void readColorsT(const uint8_t *line, int x, int n, Color *out) {
  typename FormatTraits<F>::Cursor cur;
  cur.init((void *)line, x);
  for (int i = 0; i < n; i++) {
    out[i] = FormatTraits<F>::toColor(cur.read());
    cur.next();
  }
}

template <PixelFormat F>
static void writeColorsT(uint8_t *line, int x, int n, const Color *src,
                         WriteMode mode, uint32_t opacity64) {
#if SHAPOGFX_PIE
  if constexpr (arch::PIE_565<F>) {
    if (n >= pie::LANES && mode != WriteMode::COPY &&
        mode != WriteMode::COPY_KEYED && (!BLEND || mode == WriteMode::ALPHA)) {
      pie::blendColorsRow<F == PixelFormat::RGB565_SWAPPED>(
          (uint16_t *)line + x, src, n, opacity64);
      return;
    }
  }
#endif
  typename FormatTraits<F>::Cursor cur;
  cur.init(line, x);
  for (int i = 0; i < n; i++) {
    const Color c = src[i];
    if (mode == WriteMode::COPY) {
      cur.write(FormatTraits<F>::fromColor(c));
    } else if (mode == WriteMode::COPY_KEYED) {
      if (c != 0) cur.write(FormatTraits<F>::fromColor(c));
    } else {
      const uint32_t a = (colorAlpha64(c) * opacity64) >> 6;
      if (a != 0) {
        if (!BLEND || mode == WriteMode::ALPHA) {
          cur.write(a >= 64 ? FormatTraits<F>::fromColor(c | 0xFF000000u)
                            : blendNative<F>(cur.read(),
                                             FormatTraits<F>::fromColor(c | 0xFF000000u), a));
        } else {
          // Additive: scale the color by its weight, then saturating add
          const Color scaled = makeColor(
              (colorR(c) * a) >> 6, (colorG(c) * a) >> 6, (colorB(c) * a) >> 6);
          cur.write(
              addNative<F>(cur.read(), FormatTraits<F>::fromColor(scaled)));
        }
      }
    }
    cur.next();
  }
}

namespace detail {

static void fillSpanNone(uint8_t *, int, int, const Paint &) {}

// (out of line: inlined, the switch would repeat at every Raster)
__attribute__((noinline)) FillSpanFn fillSpanFn(PixelFormat fmt) {
  FillSpanFn fn = fillSpanNone;
  withFormat(fmt, [&](auto tag) { fn = fillSpanT<decltype(tag)::value>; });
  return fn;
}

void fillSpanFmt(PixelFormat fmt, uint8_t *line, int x, int n,
                 const Paint &p) {
  fillSpanFn(fmt)(line, x, n, p);
}

void readColorsFmt(PixelFormat fmt, const uint8_t *line, int x, int n,
                   Color *out) {
  if (!isFormatEnabled(fmt)) {
    for (int i = 0; i < n; i++) out[i] = Colors::TRANSPARENT;
    return;
  }
  withFormat(fmt, [&](auto tag) {
    readColorsT<decltype(tag)::value>(line, x, n, out);
  });
}

void plotRaw(const Surface &target, int x, int y, const Paint &p) {
  withFormat(target.format, [&](auto tag) {
    constexpr PixelFormat F = decltype(tag)::value;
    typename FormatTraits<F>::Cursor cur;
    cur.init(target.linePtr(y), x);
    if (p.op == PaintOp::FILL)
      cur.write(p.native);
    else if (BLEND && p.op == PaintOp::ADD)
      cur.write(addNative<F>(cur.read(), p.native));
    else
      cur.write(blendNative<F>(cur.read(), p.native, p.alpha64));
  });
}

void writeColorsFmt(PixelFormat fmt, uint8_t *line, int x, int n,
                    const Color *src, WriteMode mode, uint32_t opacity64) {
  withFormat(fmt, [&](auto tag) {
    writeColorsT<decltype(tag)::value>(line, x, n, src, mode, opacity64);
  });
}

}  // namespace detail

// ---------------------------------------------------------------------------
// Memory and state

static constexpr size_t stackBytes() {
  return ((size_t)STACK_DEPTH * sizeof(GraphicsState2D) + 7u) & ~(size_t)7u;
}

size_t Graphics2D::arenaBytes(size_t scratchBytes) {
  return stackBytes() + 7u + scratchBytes;  // 7: alignment of the arena
}

bool Graphics2D::init(const Config &cfg, void *arena, size_t arenaSize) {
  (void)cfg;
  if (!arena) return false;
  const uintptr_t p0 = (uintptr_t)arena, p = (p0 + 7u) & ~(uintptr_t)7u;
  const size_t lost = (size_t)(p - p0);
  if (arenaSize < lost + stackBytes()) return false;
  const size_t rest = arenaSize - lost - stackBytes();
  stack_ = (GraphicsState2D *)p;
  stackTop_ = 0;
  scratch_ = (uint8_t *)(p + stackBytes());
  scratchSize_ = (uint32_t)std::min(rest, (size_t)UINT32_MAX);
  scratchTop_ = 0;
  return true;
}

void Graphics2D::deinit() {
  stack_ = nullptr;
  stackTop_ = 0;
  scratch_ = nullptr;
  scratchSize_ = scratchTop_ = 0;
}

void Graphics2D::setTarget(const Surface &target) {
  target_ = target;
  if (!isFormatEnabled(target_.format)) target_.pixels = nullptr;
  // Larger than SHAPOGFX_COORD_BITS allows: treated like a disabled format
  if (target_.width > SHAPOGFX_COORD_MAX || target_.height > SHAPOGFX_COORD_MAX)
    target_.pixels = nullptr;
  resetClipRect();
}

void Graphics2D::setClipRect(const Rect &r) {
  const Rect c = r.normalized().intersect(bounds());
  state_.clipX = (ucoord_t)c.x;
  state_.clipY = (ucoord_t)c.y;
  state_.clipWidth = (ucoord_t)c.width;
  state_.clipHeight = (ucoord_t)c.height;
}

bool Graphics2D::pushState() {
  if (!stack_ || stackTop_ >= STACK_DEPTH) return false;
  std::memcpy((void *)(stack_ + stackTop_), &state_, sizeof(state_));
  stackTop_++;
  return true;
}

void Graphics2D::popState() {
  if (!stack_ || stackTop_ <= 0) return;
  stackTop_--;
  const TextState t = state_.text;
  std::memcpy(&state_, (const void *)(stack_ + stackTop_), sizeof(state_));
  state_.text.cursorX = t.cursorX;
  state_.text.cursorY = t.cursorY;
  state_.text.lineStartX = t.lineStartX;
  setClipRect(clipRect());  // the target may have changed
  updateTransform();
}

void Graphics2D::setState(const GraphicsState2D &s) {
  state_ = s;
  if (!TRANSFORM) state_.transform = affine2f::identity();
  if (!BLEND) {
    state_.blendMode = BlendMode::ALPHA;
    state_.opacity = 255;
  }
  if (!COLOR_KEY) state_.colorKeyEnabled = false;
  setClipRect(clipRect());
  updateTransform();
}

// --- Transform ---------------------------------------------------------------

void Graphics2D::updateTransform() {
  const affine2f &m = state_.transform;
  kind_ = TransformKind::IDENTITY;
  ox_ = oy_ = 0;
  if (!TRANSFORM) return;
  // Rotations by multiples of pi leave sin() residues around 1e-7: those
  // are not worth the rotated code paths
  constexpr float EPS = 1e-6f;
  if (!(std::fabs(m.b) < EPS && std::fabs(m.c) < EPS)) {
    kind_ = TransformKind::AFFINE;
  } else if (m.a == 1.0f && m.d == 1.0f) {
    ox_ = snap(m.tx);
    oy_ = snap(m.ty);
    kind_ = (m.tx == 0.0f && m.ty == 0.0f) ? TransformKind::IDENTITY
                                           : TransformKind::TRANSLATE;
  } else {
    kind_ = TransformKind::SCALE;
  }
}

void Graphics2D::setTransform(const affine2f &m) {
  if (!TRANSFORM) return;
  state_.transform = m;
  updateTransform();
}

void Graphics2D::resetTransform() { setTransform(affine2f::identity()); }

void Graphics2D::applyTransform(const affine2f &m) {
  if (!TRANSFORM) return;
  state_.transform.multiply(m);
  updateTransform();
}

void Graphics2D::translate(float x, float y) {
  if (!TRANSFORM) return;
  affine2f &m = state_.transform;
  m.tx += m.a * x + m.c * y;
  m.ty += m.b * x + m.d * y;
  updateTransform();
}

void Graphics2D::scale(float sx, float sy) {
  if (!TRANSFORM) return;
  affine2f &m = state_.transform;
  m.a *= sx;
  m.b *= sx;
  m.c *= sy;
  m.d *= sy;
  updateTransform();
}

void Graphics2D::rotate(float angle) {
  applyTransform(affine2f::rotation(angle));
}

void Graphics2D::rotate(float angle, float cx, float cy) {
  applyTransform(affine2f::rotation(angle, cx, cy));
}

namespace detail {

bool AffineQ::from(const affine2f &m, AffineQ &q) {
  return floatToFixed(m.a, LIN, q.a) && floatToFixed(m.b, LIN, q.b) &&
         floatToFixed(m.c, LIN, q.c) && floatToFixed(m.d, LIN, q.d) &&
         floatToFixed(m.tx, POS, q.tx) && floatToFixed(m.ty, POS, q.ty);
}

bool AffineQ::mul(const AffineQ &m, const AffineQ &n, AffineQ &out) {
  bool ok = true;
  // (two products of 31-bit entries and the rounding fit 64 bits)
  auto fit = [&ok](int64_t v) {
    if (v > INT32_MAX || v < -INT32_MAX) {
      ok = false;
      return v < 0 ? -INT32_MAX : INT32_MAX;
    }
    return (int32_t)v;
  };
  constexpr int64_t HALF = (int64_t)1 << (LIN - 1);
  const AffineQ r = {
      fit(((int64_t)m.a * n.a + (int64_t)m.c * n.b + HALF) >> LIN),
      fit(((int64_t)m.b * n.a + (int64_t)m.d * n.b + HALF) >> LIN),
      fit(((int64_t)m.a * n.c + (int64_t)m.c * n.d + HALF) >> LIN),
      fit(((int64_t)m.b * n.c + (int64_t)m.d * n.d + HALF) >> LIN),
      fit((((int64_t)m.a * n.tx + (int64_t)m.c * n.ty + HALF) >> LIN) + m.tx),
      fit((((int64_t)m.b * n.tx + (int64_t)m.d * n.ty + HALF) >> LIN) + m.ty)};
  out = r;
  return ok;
}

affine2f AffineQ::toFloat() const {
  return {fixedToFloat(a, LIN),  fixedToFloat(b, LIN),  fixedToFloat(c, LIN),
          fixedToFloat(d, LIN),  fixedToFloat(tx, POS), fixedToFloat(ty, POS)};
}

void G2Impl::setTransformFixed(Graphics2D &g, const AffineQ &q) {
  if (!TRANSFORM) return;
  g.state_.transform = q.toFloat();
  // The kind as updateTransform() finds it, in integers (1e-6 is 17 in
  // 8.24); the offsets of a translation are left to it
  constexpr int32_t EPS = 17, ONE = 1 << AffineQ::LIN;
  g.ox_ = g.oy_ = 0;
  if (q.b <= -EPS || q.b >= EPS || q.c <= -EPS || q.c >= EPS) {
    g.kind_ = TransformKind::AFFINE;
  } else if (q.a == ONE && q.d == ONE) {
    g.updateTransform();
  } else {
    g.kind_ = TransformKind::SCALE;
  }
}

void G2Impl::mapPixel(const Graphics2D &g, float x, float y, int &px,
                      int &py) {
  const vec2f v = g.state_.transform.apply(x + 0.5f, y + 0.5f);
  px = snap(v.x - 0.5f);
  py = snap(v.y - 0.5f);
}

Rect G2Impl::mapRectSigned(const Graphics2D &g, const RectF &r) {
  const affine2f &m = g.state_.transform;
  const int x0 = snap(m.a * r.x + m.tx), x1 = snap(m.a * r.right() + m.tx);
  const int y0 = snap(m.d * r.y + m.ty), y1 = snap(m.d * r.bottom() + m.ty);
  return {x0, y0, x1 - x0, y1 - y0};
}

// --- Blend -------------------------------------------------------------------

bool G2Impl::makePaint(const Graphics2D &g, Color c, Paint &p) {
  const PixelFormat f = g.target_.format;
  const GraphicsState2D &s = g.state_;
  if (BLEND && s.blendMode == BlendMode::NONE) {
    p = {colorToNative(f, c), 64, PaintOp::FILL};
    return true;
  }
  uint32_t a = colorAlpha64(c);
  if (BLEND && s.opacity != 255) a = (a * alpha255To64(s.opacity)) >> 6;
  if (a == 0) return false;
  if (BLEND && s.blendMode == BlendMode::ADD) {
    // The color weighted by its alpha, added with saturation
    const Color scaled = makeColor((colorR(c) * a) >> 6, (colorG(c) * a) >> 6,
                                   (colorB(c) * a) >> 6);
    p = {colorToNative(f, scaled), a, PaintOp::ADD};
  } else if (a >= 64) {
    p = {colorToNative(f, c | 0xFF000000u), 64, PaintOp::FILL};
  } else {
    p = {colorToNative(f, c), a, PaintOp::BLEND};
  }
  return true;
}

}  // namespace detail

void Graphics2D::setBlend(BlendMode mode, int opacity) {
  if (!BLEND) return;
  state_.blendMode = mode;
  state_.opacity = (uint8_t)clampInt(0, 255, opacity);
}

// --- Color key -----------------------------------------------------------------

void Graphics2D::setColorKey(Color key) {
  if (!COLOR_KEY) return;
  state_.colorKey = key;
  state_.colorKeyEnabled = true;
}

void Graphics2D::clearColorKey() { state_.colorKeyEnabled = false; }

// ---------------------------------------------------------------------------
// Pixels and rectangles

void Graphics2D::clear(Color c) {
  if (!hasTarget()) return;
  G2Impl::raster(*this).rect(clipRect(),
                             {colorToNative(target_.format, c), 64,
                              PaintOp::FILL});
}

void Graphics2D::setPixel(int x, int y, Color c, bool transformed) {
  if (!hasTarget()) return;
  Paint p;
  if (!G2Impl::makePaintInline(*this, c, p)) return;
  if (transformed) {
    if (kind_ <= TransformKind::TRANSLATE) {
      x += ox_;
      y += oy_;
    } else {
      G2Impl::mapPixel(*this, (float)x, (float)y, x, y);
    }
  }
  if (clipRect().contains(x, y)) plotRaw(target_, x, y, p);
}

Color Graphics2D::getPixel(int x, int y, bool transformed) const {
  if (!hasTarget()) return Colors::TRANSPARENT;
  if (transformed) {
    if (kind_ <= TransformKind::TRANSLATE) {
      x += ox_;
      y += oy_;
    } else {
      G2Impl::mapPixel(*this, (float)x, (float)y, x, y);
    }
  }
  if (!bounds().contains(x, y)) return Colors::TRANSPARENT;
  Color c;
  readColorsFmt(target_.format, target_.linePtr(y), x, 1, &c);
  return c;
}

// ---------------------------------------------------------------------------
// Raw pixel operations. A row is taken as the bytes it occupies in memory
// (the pixels of GRAY1 and RGB444 as a bit stream, MSB first): the ragged
// ends byte by byte, the rest 32 bits at a time from an aligned address.

// v op operand (NOT is XOR with all ones)
template <BitOp OP>
static inline uint32_t bitOpWord(uint32_t v, uint32_t operand) {
  if constexpr (OP == BitOp::AND) {
    return v & operand;
  } else if constexpr (OP == BitOp::OR) {
    return v | operand;
  } else {
    return v ^ operand;
  }
}

// Bits [bit0, bit1) of `line` op the byte pattern `pat`: pat[i % 12] goes
// with byte i of the row (the pattern repeats every 1, 2 or 3 bytes; 12 is a
// multiple of the 4 of a word), and pat holds it twice so that 12 bytes from
// any phase are contiguous.
template <BitOp OP>
static void bitOpRow(uint8_t *line, uint32_t bit0, uint32_t bit1,
                     const uint8_t *pat) {
  uint32_t b = bit0 >> 3, e = bit1 >> 3;
  const uint32_t head = bit0 & 7u, tail = bit1 & 7u;
  // A partial byte: the operand changes only the bits in `sel`
  auto partial = [&](uint32_t i, uint32_t sel) {
    const uint32_t o = pat[i % 12u];
    line[i] = (uint8_t)bitOpWord<OP>(line[i], OP == BitOp::AND ? (o | ~sel)
                                                                : (o & sel));
  };
  if (b == e) {
    partial(b, (0xFFu >> head) & ~(0xFFu >> tail));
    return;
  }
  if (head) partial(b++, 0xFFu >> head);
  if (tail) partial(e, ~(0xFFu >> tail));
  while (b < e && ((uintptr_t)(line + b) & 3u)) {
    line[b] = (uint8_t)bitOpWord<OP>(line[b], pat[b % 12u]);
    b++;
  }
  uint32_t n = (e - b) >> 2;
  if (n) {
    uint32_t w[3];
    std::memcpy(w, pat + b % 12u, sizeof(w));
    uint32_t *d = (uint32_t *)(line + b);
    b += n * 4u;
    for (; n >= 3; n -= 3) {
      d[0] = bitOpWord<OP>(d[0], w[0]);
      d[1] = bitOpWord<OP>(d[1], w[1]);
      d[2] = bitOpWord<OP>(d[2], w[2]);
      d += 3;
    }
    if (n > 0) d[0] = bitOpWord<OP>(d[0], w[0]);
    if (n > 1) d[1] = bitOpWord<OP>(d[1], w[1]);
  }
  while (b < e) {
    line[b] = (uint8_t)bitOpWord<OP>(line[b], pat[b % 12u]);
    b++;
  }
}

using BitOpRowFn = void (*)(uint8_t *, uint32_t, uint32_t, const uint8_t *);

// The byte pattern of bitOpRow() for the native pixel value v
static void bitOpPattern(PixelFormat fmt, uint32_t v, uint8_t pat[24]) {
  uint8_t unit[3];
  int period;
  if (fmt == PixelFormat::GRAY1) {
    unit[0] = (v & 1u) ? 0xFF : 0x00;
    period = 1;
  } else if (fmt == PixelFormat::RGB444) {
    // Two pixels in three bytes: R1G1 B1R2 G2B2
    v &= 0xFFFu;
    unit[0] = (uint8_t)(v >> 4);
    unit[1] = (uint8_t)((v << 4) | (v >> 8));
    unit[2] = (uint8_t)v;
    period = 3;
  } else {
    const uint16_t h = fmt == PixelFormat::RGB565_SWAPPED
                           ? bswap16((uint16_t)v)
                           : (uint16_t)v;
    std::memcpy(unit, &h, 2);
    period = 2;
  }
  for (int i = 0; i < 24; i++) pat[i] = unit[i % period];
}

// The rectangle r within the target and the clip rectangle; false if empty
static bool rawRect(const Graphics2D &g, const Rect &r, int &x0, int &y0,
                    int &x1, int &y1) {
  if (!g.hasTarget() || !isFormatEnabled(g.format())) return false;
  const Rect n = r.normalized(), c = g.clipRect();
  x0 = std::max(n.x, c.x);
  y0 = std::max(n.y, c.y);
  x1 = std::min(n.right(), c.right());
  y1 = std::min(n.bottom(), c.bottom());
  return x0 < x1 && y0 < y1;
}

void Graphics2D::bitOpPhysRect(const Rect &r, BitOp op, uint32_t operand) {
  int x0, y0, x1, y1;
  if (!rawRect(*this, r, x0, y0, x1, y1)) return;
  uint8_t pat[24];
  bitOpPattern(target_.format, op == BitOp::NOT ? 0xFFFFFFFFu : operand, pat);
  const BitOpRowFn row = op == BitOp::AND  ? bitOpRow<BitOp::AND>
                         : op == BitOp::OR ? bitOpRow<BitOp::OR>
                                           : bitOpRow<BitOp::XOR>;
  const uint32_t bpp = (uint32_t)bitsPerPixel(target_.format);
  for (int y = y0; y < y1; y++) {
    row(target_.linePtr(y), (uint32_t)x0 * bpp, (uint32_t)x1 * bpp, pat);
  }
}

// darkenPhysRect() and lightenPhysRect() as one bit expression on 32 bits of memory:
//   ((w >> 1) & SHR) | ((w << 15) & ROT) | (w & KEEP) | (lighten ? MSB : 0)
// Every term stays within a byte (RGB444) or a 16-bit pixel, so a word of
// two pixels, a lone pixel or a byte goes through it alike, in either byte
// order. RGB565_SWAPPED rotates each 16-bit pixel right by one (ROT brings
// bit 0 to the top), which moves every field of the swapped value to its
// halved place at once.
template <PixelFormat F>
struct ToneMasks;
template <>
struct ToneMasks<PixelFormat::RGB444> {
  static constexpr uint32_t SHR = 0x77777777u, ROT = 0, KEEP = 0;
  static constexpr uint32_t MSB = 0x88888888u;
};
template <>
struct ToneMasks<PixelFormat::ARGB4444> {
  static constexpr uint32_t SHR = 0x07770777u, ROT = 0, KEEP = 0xF000F000u;
  static constexpr uint32_t MSB = 0x08880888u;
};
template <>
struct ToneMasks<PixelFormat::RGB565_SWAPPED> {
  // RRRRRGGG GGGBBBBB in memory: GGGBBBBB RRRRRGGG as a uint16_t
  static constexpr uint32_t SHR = 0x6F7B6F7Bu, ROT = 0x80008000u, KEEP = 0;
  static constexpr uint32_t MSB = 0x10841084u;
};
template <>
struct ToneMasks<PixelFormat::RGB565> {
  static constexpr uint32_t SHR = 0x7BEF7BEFu, ROT = 0, KEEP = 0;
  static constexpr uint32_t MSB = 0x84108410u;
};

template <PixelFormat F>
static inline uint32_t toneWord(uint32_t w, uint32_t msb) {
  using M = ToneMasks<F>;
  uint32_t r = ((w >> 1) & M::SHR) | msb;
  if constexpr (M::ROT != 0) r |= (w << 15) & M::ROT;
  if constexpr (M::KEEP != 0) r |= w & M::KEEP;
  return r;
}

// Whole pixels (RGB444: whole bytes) [p, end)
template <PixelFormat F>
static void toneRow(uint8_t *p, uint8_t *end, uint32_t msb) {
  using U = std::conditional_t<F == PixelFormat::RGB444, uint8_t, uint16_t>;
  while (p < end && ((uintptr_t)p & 3u)) {
    *(U *)p = (U)toneWord<F>(*(U *)p, msb);
    p += sizeof(U);
  }
  uint32_t *d = (uint32_t *)p;
  uint32_t n = (uint32_t)(end - p) >> 2;
  p += n * 4u;
  for (; n >= 4; n -= 4) {
    d[0] = toneWord<F>(d[0], msb);
    d[1] = toneWord<F>(d[1], msb);
    d[2] = toneWord<F>(d[2], msb);
    d[3] = toneWord<F>(d[3], msb);
    d += 4;
  }
  while (n-- > 0) {
    *d = toneWord<F>(*d, msb);
    d++;
  }
  while (p < end) {
    *(U *)p = (U)toneWord<F>(*(U *)p, msb);
    p += sizeof(U);
  }
}

static void toneRect(Graphics2D &g, const Rect &r, bool lighten) {
  int x0, y0, x1, y1;
  if (!rawRect(g, r, x0, y0, x1, y1)) return;
  const Surface &t = g.target();
  withFormat(t.format, [&](auto tag) {
    constexpr PixelFormat F = decltype(tag)::value;
    if constexpr (F == PixelFormat::GRAY1) {
      // A checkerboard: darken keeps the pixels with (x + y) even, lighten
      // sets those with (x + y) odd
      const BitOpRowFn row =
          lighten ? bitOpRow<BitOp::OR> : bitOpRow<BitOp::AND>;
      for (int y = y0; y < y1; y++) {
        uint8_t pat[24];
        std::memset(pat, ((y & 1) != 0) == lighten ? 0xAA : 0x55, sizeof(pat));
        row(t.linePtr(y), (uint32_t)x0, (uint32_t)x1, pat);
      }
    } else {
      const uint32_t msb = lighten ? ToneMasks<F>::MSB : 0u;
      const uint32_t bpp = (uint32_t)bitsPerPixel(F);
      for (int y = y0; y < y1; y++) {
        uint8_t *line = t.linePtr(y);
        uint8_t *p = line + (uint32_t)x0 * bpp / 8u;
        uint8_t *end = line + (uint32_t)x1 * bpp / 8u;
        if constexpr (F == PixelFormat::RGB444) {
          // An odd x0 starts, an odd x1 ends in the middle of a byte
          if (x0 & 1) {
            *p = (uint8_t)((*p & 0xF0u) | (toneWord<F>(*p, msb) & 0x0Fu));
            p++;
          }
          if (x1 & 1) {
            *end = (uint8_t)((*end & 0x0Fu) | (toneWord<F>(*end, msb) & 0xF0u));
          }
        }
        toneRow<F>(p, end, msb);
      }
    }
  });
}

void Graphics2D::darkenPhysRect(const Rect &r) { toneRect(*this, r, false); }
void Graphics2D::lightenPhysRect(const Rect &r) { toneRect(*this, r, true); }

bool Graphics2D::fromTarget(const vec2f &p, vec2f &out) const {
  affine2f inv = affine2f::identity();
  if (!state_.transform.invert(inv)) return false;
  out = inv.apply(p);
  return true;
}

Color texturePixel(const Texture &t, int x, int y) {
  if (!t.pixels || x < 0 || y < 0 || x >= t.width || y >= t.height) {
    return Colors::TRANSPARENT;
  }
  Color c;
  readColorsFmt(t.format, t.linePtr(y), x, 1, &c);
  return c;
}

Color texturePixel(const Texture &t, int x, int y, Color key) {
  const Color c = texturePixel(t, x, y);
  // The conversion to Color is one-to-one: the same test as on the native
  // pixels
  if (c == nativeToColor(t.format, colorToNative(t.format, key))) {
    return Colors::TRANSPARENT;
  }
  return c;
}

// A continuous rectangle through the transform (normalized)
static void fillRectF(Graphics2D &g, const RectF &r, const Paint &p) {
  if (!TRANSFORM || G2Impl::kind(g) <= TransformKind::SCALE) {
    G2Impl::raster(g).rect(G2Impl::mapRectSigned(g, r).normalized(), p);
    return;
  }
  const vec2f v[4] = {
      {r.x, r.y}, {r.right(), r.y}, {r.right(), r.bottom()}, {r.x, r.bottom()}};
  G2Impl::fillPolygon(g, nullptr, v, 4, p);
}

void Graphics2D::fillRect(const Rect &r, Color c) {
  if (!hasTarget()) return;
  Paint p;
  if (!G2Impl::makePaintInline(*this, c, p)) return;
  if (kind_ <= TransformKind::TRANSLATE) {
    // Whole pixels: nothing to antialias
    fillRectRaw(target_, clipRect(), r.normalized().offset(ox_, oy_), p);
    return;
  }
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::fillRectAA(*this, RectF(r).normalized(), c);
    return;
  }
  fillRectF(*this, RectF(r).normalized(), p);
}

void Graphics2D::fillRect(const RectF &r, Color c) {
  if (!hasTarget()) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::fillRectAA(*this, r.normalized(), c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  fillRectF(*this, r.normalized(), p);
}

// The pixels of `outer` outside `inner` (target pixels, normalized)
static void fillFrame(const Raster &ras, const Rect &outer, const Rect &inner,
                      const Paint &p) {
  if (inner.isEmpty()) {
    ras.rect(outer, p);
    return;
  }
  ras.rect({outer.x, outer.y, outer.width, inner.y - outer.y}, p);
  ras.rect({outer.x, inner.bottom(), outer.width, outer.bottom() - inner.bottom()},
           p);
  ras.rect({outer.x, inner.y, inner.x - outer.x, inner.height}, p);
  ras.rect({inner.right(), inner.y, outer.right() - inner.right(), inner.height},
           p);
}

// Outline of a continuous rectangle (normalized), `t` wide inside it
static void drawRectF(Graphics2D &g, const RectF &r, float t, const Paint &p) {
  const RectF in = {r.x + t, r.y + t, r.width - 2.0f * t, r.height - 2.0f * t};
  if (!TRANSFORM || G2Impl::kind(g) <= TransformKind::SCALE) {
    const Rect outer = G2Impl::mapRectSigned(g, r).normalized();
    const Rect inner = in.isEmpty() ? Rect{0, 0, 0, 0}
                                    : G2Impl::mapRectSigned(g, in).normalized();
    fillFrame(G2Impl::raster(g), outer, inner, p);
    return;
  }
  if (in.isEmpty()) {
    fillRectF(g, r, p);
    return;
  }
  // Both outlines as one polygon, joined by an edge walked there and back
  // (the even-odd rule cancels it)
  const vec2f v[10] = {{r.x, r.y},         {r.right(), r.y},
                       {r.right(), r.bottom()}, {r.x, r.bottom()},
                       {r.x, r.y},         {in.x, in.y},
                       {in.x, in.bottom()}, {in.right(), in.bottom()},
                       {in.right(), in.y}, {in.x, in.y}};
  G2Impl::fillPolygon(g, nullptr, v, 10, p);
}

void Graphics2D::drawRect(const Rect &rect, Color c, int thickness) {
  if (!hasTarget() || thickness <= 0) return;
  const Rect r = rect.normalized();
  if (r.isEmpty()) return;
  if (kind_ > TransformKind::TRANSLATE && G2Impl::wantsAntialias(*this)) {
    G2Impl::drawRectAA(*this, RectF(r), (float)thickness, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  if (kind_ <= TransformKind::TRANSLATE) {
    const Rect outer = r.offset(ox_, oy_);
    Rect inner = {outer.x + thickness, outer.y + thickness,
                  outer.width - 2 * thickness, outer.height - 2 * thickness};
    if (inner.isEmpty()) inner = {0, 0, 0, 0};
    fillFrame(G2Impl::raster(*this), outer, inner, p);
    return;
  }
  drawRectF(*this, RectF(r), (float)thickness, p);
}

void Graphics2D::drawRect(const RectF &rect, Color c, float thickness) {
  if (!hasTarget() || !(thickness > 0.0f)) return;
  const RectF r = rect.normalized();
  if (r.isEmpty()) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::drawRectAA(*this, r, thickness, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  drawRectF(*this, r, thickness, p);
}

void Graphics2D::drawHLine(int x, int y, int w, Color c) {
  if (!TRANSFORM || kind_ <= TransformKind::TRANSLATE) {
    fillRect(x, y, w, 1, c);
    return;
  }
  if (w == 0) return;
  if (w < 0) {
    x += w;
    w = -w;
  }
  drawLine(x, y, x + w - 1, y, c);
}

void Graphics2D::drawVLine(int x, int y, int h, Color c) {
  if (!TRANSFORM || kind_ <= TransformKind::TRANSLATE) {
    fillRect(x, y, 1, h, c);
    return;
  }
  if (h == 0) return;
  if (h < 0) {
    y += h;
    h = -h;
  }
  drawLine(x, y, x, y + h - 1, c);
}

// ---------------------------------------------------------------------------
// Lines

// A segment within +-LINE_SAFE of (ox, oy), in the format F: the format is
// switched once per segment, the pixels are written through the cursor of
// the format (a run at a time along a row for shallow lines, a pixel per
// row for steep ones)
template <PixelFormat F>
static void drawLineSafeT(const Raster &ras, int x0, int y0, int x1, int y1,
                          int ox, int oy, const Paint &p) {
  using Cursor = typename FormatTraits<F>::Cursor;
  const Rect &clip = ras.clip;
  const Surface &target = ras.target;
  // Walk the major axis (i) with a 16.16 fixed-point minor coordinate (j),
  // skipping the parts outside the clip rectangle along the major axis.
  const bool steep = std::abs(y1 - y0) > std::abs(x1 - x0);
  int oi = ox, oj = oy;
  if (steep) {
    std::swap(x0, y0);
    std::swap(x1, y1);
    std::swap(oi, oj);
  }
  if (x0 > x1) {
    std::swap(x0, x1);
    std::swap(y0, y1);
  }
  const int iMin = (steep ? clip.y : clip.x) - oi;
  const int iMax = (steep ? clip.bottom() : clip.right()) - 1 - oi;
  const int jMin = (steep ? clip.x : clip.y) - oj;
  const int jMax = (steep ? clip.right() : clip.bottom()) - 1 - oj;
  const int di = x1 - x0;
  const int dj = y1 - y0;  // |dj| <= di <= 2 * LINE_SAFE < 32768
  const int32_t slope = di ? (int32_t)((dj * 65536) / di) : 0;
  const int iStart = std::max(x0, iMin), iEnd = std::min(x1, iMax);
  if (iStart > iEnd) return;
  int32_t jf = (int32_t)y0 * 65536 + 0x8000 + slope * (iStart - x0);

  if (steep) {
    // A pixel per row: x = j + oj on row i + oi (runs would gain nothing)
    uint8_t *line = target.linePtr(iStart + oi);
    Cursor cur;
    if (p.op == PaintOp::FILL) {
      for (int i = iStart; i <= iEnd; i++, jf += slope, line += target.stride) {
        const int j = jf >> 16;
        if (j < jMin || j > jMax) continue;
        cur.init(line, j + oj);
        cur.write(p.native);
      }
    } else if (BLEND && p.op == PaintOp::ADD) {
      for (int i = iStart; i <= iEnd; i++, jf += slope, line += target.stride) {
        const int j = jf >> 16;
        if (j < jMin || j > jMax) continue;
        cur.init(line, j + oj);
        cur.write(addNative<F>(cur.read(), p.native));
      }
    } else {
      for (int i = iStart; i <= iEnd; i++, jf += slope, line += target.stride) {
        const int j = jf >> 16;
        if (j < jMin || j > jMax) continue;
        cur.init(line, j + oj);
        cur.write(blendNative<F>(cur.read(), p.native, p.alpha64));
      }
    }
    return;
  }

  // Group consecutive major-axis steps with the same minor coordinate (row
  // j + oj) into runs
  int i = iStart;
  while (i <= iEnd) {
    const int j = jf >> 16;
    int k = i;
    while (k < iEnd && ((jf + slope) >> 16) == j) {
      jf += slope;
      k++;
    }
    jf += slope;
    if (j >= jMin && j <= jMax)
      fillSpanT<F>(target.linePtr(j + oj), i + oi, k - i + 1, p);
    i = k + 1;
  }
}

static inline void drawLineSafe(const Raster &ras, int x0, int y0, int x1,
                                int y1, int ox, int oy, const Paint &p) {
  withFormat(ras.target.format, [&](auto tag) {
    drawLineSafeT<decltype(tag)::value>(ras, x0, y0, x1, y1, ox, oy, p);
  });
}

void detail::drawLineRaw(const Raster &ras, int x0, int y0, int x1, int y1,
                         const Paint &p) {
  const Rect &clip = ras.clip;
  if (clip.isEmpty()) return;
  const int ox = ras.originX(), oy = ras.originY();
  // The clip rectangle, relative
  const int cx0 = clip.x - ox, cx1 = clip.right() - 1 - ox;
  const int cy0 = clip.y - oy, cy1 = clip.bottom() - 1 - oy;
  auto lineSafe = [](int v) { return v >= -LINE_SAFE && v <= LINE_SAFE; };

  // A segment reaching beyond +-LINE_SAFE is halved until its parts either
  // miss the clip rectangle or fit (a split point is rounded to a whole
  // pixel, which a line reaching thousands of pixels off screen does not
  // show). Each level leaves one half pending, so the stack stays short.
  struct Seg {
    int x0, y0, x1, y1;
  };
  Seg stack[40];
  int sp = 0;
  stack[sp++] = {clampInput(x0) - ox, clampInput(y0) - oy, clampInput(x1) - ox,
                 clampInput(y1) - oy};
  while (sp > 0) {
    Seg s = stack[--sp];
    if (std::max(s.x0, s.x1) < cx0 || std::min(s.x0, s.x1) > cx1 ||
        std::max(s.y0, s.y1) < cy0 || std::min(s.y0, s.y1) > cy1)
      continue;
    if (!lineSafe(s.x0) || !lineSafe(s.y0) || !lineSafe(s.x1) ||
        !lineSafe(s.y1)) {
      if (std::abs(s.x1 - s.x0) <= 2 && std::abs(s.y1 - s.y0) <= 2) {
        // A few pixels at the far edge of a clip rectangle nearly 32768
        // pixels wide: clamping cannot bend it visibly
        auto cl = [](int v) {
          return std::max(-LINE_SAFE, std::min(LINE_SAFE, v));
        };
        s = {cl(s.x0), cl(s.y0), cl(s.x1), cl(s.y1)};
      } else if (sp + 2 <= (int)(sizeof(stack) / sizeof(stack[0]))) {
        const int mx = (s.x0 >> 1) + (s.x1 >> 1) + (s.x0 & s.x1 & 1);
        const int my = (s.y0 >> 1) + (s.y1 >> 1) + (s.y0 & s.y1 & 1);
        stack[sp++] = {mx, my, s.x1, s.y1};
        stack[sp++] = {s.x0, s.y0, mx, my};
        continue;
      } else {
        continue;  // unreachable: every split halves the extent
      }
    }
    drawLineSafe(ras, s.x0, s.y0, s.x1, s.y1, ox, oy, p);
  }
}

void Graphics2D::drawLine(int x0, int y0, int x1, int y1, Color c) {
  if (!hasTarget()) return;
  if (G2Impl::wantsAntialias(*this)) {
    const vec2i v[2] = {{x0, y0}, {x1, y1}};
    G2Impl::strokePointsAA(*this, v, nullptr, 2, false, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  if (kind_ <= TransformKind::TRANSLATE) {
    drawLineRaw(G2Impl::raster(*this), clampInput(x0) + ox_,
                clampInput(y0) + oy_, clampInput(x1) + ox_,
                clampInput(y1) + oy_, p);
    return;
  }
  G2Impl::mapPixel(*this, (float)x0, (float)y0, x0, y0);
  G2Impl::mapPixel(*this, (float)x1, (float)y1, x1, y1);
  drawLineRaw(G2Impl::raster(*this), x0, y0, x1, y1, p);
}

void Graphics2D::drawLine(const vec2f &a, const vec2f &b, Color c) {
  if (!hasTarget()) return;
  if (G2Impl::wantsAntialias(*this)) {
    const vec2f v[2] = {a, b};
    G2Impl::strokePointsAA(*this, nullptr, v, 2, false, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  int x0, y0, x1, y1;
  G2Impl::mapPixel(*this, a.x, a.y, x0, y0);
  G2Impl::mapPixel(*this, b.x, b.y, x1, y1);
  drawLineRaw(G2Impl::raster(*this), x0, y0, x1, y1, p);
}

void Graphics2D::drawPolyline(const vec2i *pts, int n, Color c) {
  if (!hasTarget() || !pts) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::strokePointsAA(*this, pts, nullptr, n, false, c);
    return;
  }
  for (int i = 1; i < n; i++) drawLine(pts[i - 1], pts[i], c);
}

void Graphics2D::drawPolyline(const vec2f *pts, int n, Color c) {
  if (!hasTarget() || !pts) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::strokePointsAA(*this, nullptr, pts, n, false, c);
    return;
  }
  for (int i = 1; i < n; i++) drawLine(pts[i - 1], pts[i], c);
}

void Graphics2D::drawPolygon(const vec2i *pts, int n, Color c) {
  if (!hasTarget() || !pts || n < 2) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::strokePointsAA(*this, pts, nullptr, n, n > 2, c);
    return;
  }
  drawPolyline(pts, n, c);
  if (n > 2) drawLine(pts[n - 1], pts[0], c);
}

void Graphics2D::drawPolygon(const vec2f *pts, int n, Color c) {
  if (!hasTarget() || !pts || n < 2) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::strokePointsAA(*this, nullptr, pts, n, n > 2, c);
    return;
  }
  drawPolyline(pts, n, c);
  if (n > 2) drawLine(pts[n - 1], pts[0], c);
}

void Graphics2D::fillPolygon(const vec2i *pts, int n, Color c) {
  if (!hasTarget() || !pts || n < 3) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::fillPolygonAA(*this, pts, nullptr, n, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  G2Impl::fillPolygon(*this, pts, nullptr, n, p, true);
}

void Graphics2D::fillPolygon(const vec2f *pts, int n, Color c) {
  if (!hasTarget() || !pts || n < 3) return;
  if (G2Impl::wantsAntialias(*this)) {
    G2Impl::fillPolygonAA(*this, nullptr, pts, n, c);
    return;
  }
  Paint p;
  if (!G2Impl::makePaint(*this, c, p)) return;
  G2Impl::fillPolygon(*this, nullptr, pts, n, p, true);
}

// ---------------------------------------------------------------------------
// Text

void Graphics2D::setFont(Font font) {
  TextState &t = state_.text;
  t.font = Font();
  t.ascent = 0;
  t.lineHeight = 0;
  if (const GFXfont *f = font.gfx()) {
    t.font = font;
    int ascent = 0, maxBottom = 0;
    const int count = f->last - f->first + 1;
    for (int i = 0; i < count; i++) {
      const GFXglyph &g = f->glyph[i];
      const int top = -g.yOffset;  // pixels above the baseline
      if (i == 0 || top > ascent) ascent = top;
      const int bottom = g.yOffset + g.height;  // pixels below the baseline
      if (i == 0 || bottom > maxBottom) maxBottom = bottom;
    }
    t.ascent = (int16_t)ascent;
    t.lineHeight = (int16_t)(ascent + maxBottom);
    return;
  }
  if (const lv_font_t *f = font.lvgl()) {
    // (an LVGL font gives its line box directly)
    if (!lvfont::usable(f)) return;
    t.font = font;
    t.ascent = (int16_t)(f->line_height - f->base_line);
    t.lineHeight = (int16_t)f->line_height;
  }
}

size_t Graphics2D::glyphScratchBytes(Font font) {
  const lv_font_t *f = font.lvgl();
  return f ? lvfont::scratchBytes(f) : 0;
}

size_t Graphics2D::glyphScratchBytes(Font font, int outlineWidth, int shadowX,
                                     int shadowY) {
  // The largest glyph box of the font
  int w = 0, h = 0;
  size_t expanded = 0;  // a compressed glyph first expanded whole
  if (const GFXfont *f = font.gfx()) {
    for (int i = 0; i <= f->last - f->first; i++) {
      w = std::max(w, (int)f->glyph[i].width);
      h = std::max(h, (int)f->glyph[i].height);
    }
  } else if (const lv_font_t *f = font.lvgl()) {
    lvfont::maxBox(f, w, h);
    expanded = (size_t)w * (size_t)h;
  }
  if (w == 0 || h == 0) return glyphScratchBytes(font);
  const int r = std::clamp(outlineWidth, 0, 3);
  const int sx = std::abs(std::clamp(shadowX, -4, 4)), sy = std::abs(std::clamp(shadowY, -4, 4));
  // The effect inside a border of a pixel, 8-byte aligned after the glyph
  const size_t effect = (size_t)(w + 2 * (r + sx) + 2) * (size_t)(h + 2 * r + sy + 2);
  return std::max(glyphScratchBytes(font), ((expanded + 7) & ~(size_t)7) + effect);
}

// Metrics of the font without a width
static TextMetrics lineMetrics(const Graphics2D &g) {
  TextMetrics m;
  const TextState &t = g.textState();
  if (!t.font) return m;
  m.ascent = t.ascent;
  m.height = t.lineHeight;
  m.lineAdvance = t.font.gfx() ? t.font.gfx()->yAdvance : t.lineHeight;
  return m;
}

// Advance of a code point (0 if the font lacks it), with the kerning of an
// LVGL font before `next` (0: none)
static int advanceOf(const TextState &t, int code, int next) {
  if (const GFXfont *f = t.font.gfx()) {
    if (code < f->first || code > f->last) return 0;
    return f->glyph[code - f->first].xAdvance;
  }
  if (const lv_font_t *f = t.font.lvgl()) {
    lvfont::Glyph gl;
    if (code <= 0 || !lvfont::find(f, (uint32_t)code, gl)) return 0;
    return lvfont::advance(gl, next > 0 ? (uint32_t)next : 0u);
  }
  return 0;
}

// The code point after p on the same line, 0 at the end of the line
static int peekCodePoint(const char *p) {
  if (*p == '\0' || *p == '\n') return 0;
  return nextCodePoint(p);
}

// The box of a glyph's bitmap relative to the pen (x) and the top of the
// line box (y); false when the font lacks the glyph or it has no pixels
static bool glyphBox(const TextState &t, int code, Rect &box) {
  if (const GFXfont *f = t.font.gfx()) {
    if (code < f->first || code > f->last) return false;
    const GFXglyph &gl = f->glyph[code - f->first];
    box = {gl.xOffset, t.ascent + gl.yOffset, gl.width, gl.height};
    return gl.width != 0 && gl.height != 0;
  }
  if (const lv_font_t *f = t.font.lvgl()) {
    lvfont::Glyph gl;
    if (code <= 0 || !lvfont::find(f, (uint32_t)code, gl)) return false;
    box = {gl.g->ofs_x, t.ascent - (gl.g->box_h + gl.g->ofs_y), gl.g->box_w, gl.g->box_h};
    return gl.g->box_w != 0 && gl.g->box_h != 0;
  }
  return false;
}

// Advance width of the line that starts at p
static int lineWidth(const TextState &t, const char *p) {
  int w = 0;
  while (*p && *p != '\n') {
    const int code = nextCodePoint(p);
    w += advanceOf(t, code, peekCodePoint(p));
  }
  return w;
}

// Where the line that starts at p begins, relative to the x it is drawn at
static int alignOffset(const TextState &t, const char *p) {
  if (t.align == TextAlign::LEFT) return 0;
  const int w = lineWidth(t, p);
  return t.align == TextAlign::CENTER ? -(w / 2) - (w & 1) : -w;
}

// The ink box of a metrics grown by a glyph's box at (x, y)
static void addInk(TextMetrics &m, bool &any, const Rect &box, int x, int y) {
  const int l = x + box.x, t = y + box.y, r = l + box.width, b = t + box.height;
  if (!any) {
    m.inkX = l, m.inkY = t, m.inkWidth = box.width, m.inkHeight = box.height;
    any = true;
    return;
  }
  const int right = std::max(m.inkX + m.inkWidth, r), bottom = std::max(m.inkY + m.inkHeight, b);
  m.inkX = std::min(m.inkX, l);
  m.inkY = std::min(m.inkY, t);
  m.inkWidth = right - m.inkX;
  m.inkHeight = bottom - m.inkY;
}

// Metrics on the target: scaled by the lengths of the transform's axes
static TextMetricsF onTarget(const Graphics2D &g, const TextMetrics &i) {
  const affine2f &x = g.transform();
  const float sx = std::sqrt(x.a * x.a + x.b * x.b);
  const float sy = std::sqrt(x.c * x.c + x.d * x.d);
  TextMetricsF m;
  m.width = (float)i.width * sx;
  m.height = (float)i.height * sy;
  m.ascent = (float)i.ascent * sy;
  m.lineAdvance = (float)i.lineAdvance * sy;
  m.inkX = (float)i.inkX * sx;
  m.inkY = (float)i.inkY * sy;
  m.inkWidth = (float)i.inkWidth * sx;
  m.inkHeight = (float)i.inkHeight * sy;
  return m;
}

TextMetrics Graphics2D::charMetrics(int code, int next) const {
  TextMetrics m = lineMetrics(*this);
  m.width = advanceOf(state_.text, code, next);
  Rect box;
  bool any = false;
  if (glyphBox(state_.text, code, box)) addInk(m, any, box, 0, 0);
  return m;
}

TextMetricsF Graphics2D::deviceCharMetrics(int code, int next) const {
  return onTarget(*this, charMetrics(code, next));
}

TextMetricsF Graphics2D::deviceTextMetrics(const char *str) const {
  return onTarget(*this, textMetrics(str));
}

TextMetrics Graphics2D::textMetrics(const char *str) const {
  TextMetrics m = lineMetrics(*this);
  const TextState &t = state_.text;
  if (!t.font) return m;
  int best = 0, w = 0, lines = 1;
  const char *p = str ? str : "";
  int x0 = alignOffset(t, p), y = 0;
  bool any = false;
  while (*p) {
    const int code = nextCodePoint(p);
    if (code == '\n') {
      best = std::max(best, w);
      w = 0;
      lines++;
      x0 = alignOffset(t, p);
      y += m.lineAdvance;
    } else {
      Rect box;
      if (glyphBox(t, code, box)) addInk(m, any, box, x0 + w, y);
      w += advanceOf(t, code, peekCodePoint(p));
    }
  }
  m.width = std::max(best, w);
  m.height += (lines - 1) * m.lineAdvance;
  return m;
}

// The glyph of a GFXfont in `color` at (x, y) (its line box), as drawChar()
// draws it
static void fillGfxGlyph(Graphics2D &g, const GFXfont &f, const GFXglyph &gl,
                         int x, int y, Color color) {
  const TextState &t = g.textState();
  Paint fg;
  if (!g.hasTarget() || gl.width == 0 || gl.height == 0 ||
      !G2Impl::makePaintInline(g, color, fg))
    return;
  const MaskSource m = {f.bitmap, (uint32_t)gl.bitmapOffset * 8u, gl.width};
  if (G2Impl::kind(g) > TransformKind::TRANSLATE && G2Impl::wantsAntialias(g)) {
    G2Impl::drawMaskAA(g, m, Rect{0, 0, gl.width, gl.height}, x + gl.xOffset,
                       y + t.ascent + gl.yOffset, color, Colors::TRANSPARENT);
    return;
  }
  G2Impl::drawMask(g, m, Rect{0, 0, gl.width, gl.height}, x + gl.xOffset,
                   y + t.ascent + gl.yOffset, &fg, nullptr);
}

namespace {
// What the fallback of an effect draws: the glyph offset
struct GfxFallback {
  Graphics2D *g;
  const GFXfont *f;
  const GFXglyph *gl;
  int x, y;
  static void draw(void *ctx, Color color, int dx, int dy) {
    const GfxFallback &c = *(const GfxFallback *)ctx;
    fillGfxGlyph(*c.g, *c.f, *c.gl, c.x + dx, c.y + dy, color);
  }
};
struct LvFallback {
  Graphics2D *g;
  const lvfont::Glyph *gl;
  int x, y;  // of the glyph's box
  static void draw(void *ctx, Color color, int dx, int dy) {
    const LvFallback &c = *(const LvFallback *)ctx;
    G2Impl::drawLvGlyph(*c.g, *c.gl, c.x + dx, c.y + dy, color);
  }
};
}  // namespace

int G2Impl::drawGlyphLayer(Graphics2D &g, int x, int y, int code, int next,
                           TextLayer layer) {
  const TextState &t = g.state_.text;
  if (const GFXfont *f = t.font.gfx()) {
    if (code < f->first || code > f->last) return 0;
    const GFXglyph &gl = f->glyph[code - f->first];
    switch (layer) {
      case TextLayer::BACKGROUND:
        if (colorA(t.background) != 0) g.fillRect(x, y, gl.xAdvance, t.lineHeight, t.background);
        break;
      case TextLayer::FILL: fillGfxGlyph(g, *f, gl, x, y, t.color); break;
      default: {
        if (gl.width == 0 || gl.height == 0) break;
        GlyphCoverage cov;
        cov.w = gl.width, cov.h = gl.height;
        cov.mask = {f->bitmap, (uint32_t)gl.bitmapOffset * 8u, gl.width};
        GfxFallback fb = {&g, f, &gl, x, y};
        drawGlyphEffect(g, cov, x + gl.xOffset, y + t.ascent + gl.yOffset, layer, GfxFallback::draw, &fb);
        break;
      }
    }
    return gl.xAdvance;
  }
  if (const lv_font_t *f = t.font.lvgl()) {
    lvfont::Glyph gl;
    if (code <= 0 || !lvfont::find(f, (uint32_t)code, gl)) return 0;
    const int adv = lvfont::advance(gl, next > 0 ? (uint32_t)next : 0u);
    // ofs_y is measured from the baseline upwards
    const int gx = x + gl.g->ofs_x, gy = y + t.ascent - (gl.g->box_h + gl.g->ofs_y);
    switch (layer) {
      case TextLayer::BACKGROUND:
        if (colorA(t.background) != 0) g.fillRect(x, y, adv, t.lineHeight, t.background);
        break;
      case TextLayer::FILL: drawLvGlyph(g, gl, gx, gy, t.color); break;
      default: {
        const int w = gl.g->box_w, h = gl.g->box_h;
        if (w == 0 || h == 0) break;
        GlyphCoverage cov;
        cov.w = w, cov.h = h;
        ScratchMark mark(g);
        if (lvfont::isCompressedGlyph(gl)) {
          // Expanded first; skipped without the room, like the glyph
          uint8_t *buf = (uint8_t *)scratchAlloc(g, (size_t)w * (size_t)h);
          if (!buf || !lvfont::expandGlyph(gl, buf, w)) break;
          cov.expanded = buf;
        } else if (!lvfont::maskOf(gl, cov.mask)) {
          cov.lv = &gl;
        }
        LvFallback fb = {&g, &gl, gx, gy};
        drawGlyphEffect(g, cov, gx, gy, layer, LvFallback::draw, &fb);
        break;
      }
    }
    return adv;
  }
  return 0;
}

// The layers a glyph or a string is drawn in, in order
static int textLayers(const TextState &t, G2Impl::TextLayer *out) {
  int n = 0;
  if (colorA(t.background) != 0) out[n++] = G2Impl::TextLayer::BACKGROUND;
#if SHAPOGFX2D_TEXT_EFFECT
  if (colorA(t.shadow) != 0) out[n++] = G2Impl::TextLayer::SHADOW;
  if (colorA(t.outline) != 0) out[n++] = G2Impl::TextLayer::OUTLINE;
#endif
  out[n++] = G2Impl::TextLayer::FILL;
  return n;
}

int Graphics2D::drawChar(int x, int y, int code, int next) {
  G2Impl::TextLayer layers[4];
  const int n = textLayers(state_.text, layers);
  int adv = 0;
  for (int i = 0; i < n; i++) adv = G2Impl::drawGlyphLayer(*this, x, y, code, next, layers[i]);
  return adv;
}

void Graphics2D::drawString(const char *str) {
  TextState &t = state_.text;
  if (!t.font || !str) return;
  const int lineAdvance = lineMetrics(*this).lineAdvance;
  G2Impl::TextLayer layers[4];
  const int n = textLayers(t, layers);
  const int startX = t.cursorX, startY = t.cursorY;
  // A string whose rows miss the clip rectangle (a band of the target that
  // holds none of it) only moves the cursor. The rows are the line boxes,
  // with the margins of the effects; an LVGL glyph may reach out of its line
  // box, so a line more on either side for those
  if (G2Impl::kind(*this) <= TransformKind::TRANSLATE) {
    int lines = 1;
    for (const char *p = str; *p; p++) lines += *p == '\n';
    int margin = t.font.lvgl() ? t.lineHeight : 0;
#if SHAPOGFX2D_TEXT_EFFECT
    const int r = colorA(t.outline) != 0 ? t.outlineWidth : 0;
    margin += r + (colorA(t.shadow) != 0 ? std::abs((int)t.shadowY) : 0);
#endif
    const int top = startY + G2Impl::offsetY(*this) - margin;
    const int bottom = startY + G2Impl::offsetY(*this) + (lines - 1) * lineAdvance + t.lineHeight + margin;
    const Rect clip = clipRect();
    if (bottom <= clip.y || top >= clip.bottom()) {
      t.cursorX = startX + alignOffset(t, str);
      for (const char *p = str; *p;) {
        const int code = nextCodePoint(p);
        if (code == '\n') {
          t.cursorX = t.lineStartX + alignOffset(t, p);
          t.cursorY += lineAdvance;
        } else {
          t.cursorX += advanceOf(t, code, peekCodePoint(p));
        }
      }
      return;
    }
  }
  for (int i = 0; i < n; i++) {
    // Every layer from the start of the string, the cursor where it ends
    t.cursorX = startX + alignOffset(t, str), t.cursorY = startY;
    for (const char *p = str; *p;) {
      const int code = nextCodePoint(p);
      if (code == '\n') {
        t.cursorX = t.lineStartX + alignOffset(t, p);
        t.cursorY += lineAdvance;
      } else {
        t.cursorX += G2Impl::drawGlyphLayer(*this, t.cursorX, t.cursorY, code, peekCodePoint(p), layers[i]);
      }
    }
  }
}

void Graphics2D::setTextOutline(Color color, int width, OutlineShape shape) {
  state_.text.outline = color;
  state_.text.outlineWidth = (uint8_t)std::clamp(width, 1, 3);
  state_.text.outlineShape = shape;
}

void Graphics2D::setTextShadow(Color color, int dx, int dy) {
  state_.text.shadow = color;
  state_.text.shadowX = (int8_t)std::clamp(dx, -4, 4);
  state_.text.shadowY = (int8_t)std::clamp(dy, -4, 4);
}

}  // namespace shapoco::gfx2d
