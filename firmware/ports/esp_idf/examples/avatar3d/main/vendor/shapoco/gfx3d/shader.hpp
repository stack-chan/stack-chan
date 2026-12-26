#ifndef SHAPOGFX3D_SHADER_HPP
#define SHAPOGFX3D_SHADER_HPP

// Custom shaders: functions of the application that take the place of the
// renderer's vertex stage and of its span rasterizer, attached to a material
// (Material::shader). Only a library built with SHAPOGFX3D_SHADER=1 calls
// them (off by default); otherwise Material::shader is ignored and the
// material draws the standard way.
//
// Vertex shader: called by putPrimitive() once per vertex and primitive (the
// vertex cache applies), it may move the vertex and decides its color and its
// texture coordinates. Span shader: called by render() for every visible run
// of pixels of a triangle, it writes them. The two share the color (3
// channels) and the texture coordinates (2), which are interpolated between
// them and may carry anything.
//
// They apply to triangles; points and lines are drawn the standard way.
//
// A vertex shader computes with scalar, vec2s and vec3s (scalar.hpp): float,
// or 16.16 fixed point in a build with SHAPOGFX3D_FIXED_POINT=1, which must
// then be defined for the application as for the library.

#include "shapoco/gfx3d/gfx3d.hpp"
#include "shapoco/gfx3d/scalar.hpp"

namespace shapoco::gfx3d {

// ---------------------------------------------------------------------------
// Vertex shader

// What a vertex shader is given: the vertex of the buffer, whichever form the
// buffer has. A Vertex in a float build; the same members in scalar in a
// fixed-point one, converted from the buffer without a float operation.
#if SHAPOGFX3D_FIXED_POINT
struct VertexIn {
  vec3s position;
  vec3s normal;
  vec2s uv;
  gfx2d::Color color;
};
#else
using VertexIn = Vertex;
#endif

// What a vertex shader decides. It starts out as given in parentheses.
struct VertexOut {
  vec3s position;    // model space; transformed and projected by the renderer
                     // (the vertex's position)
  vec3s viewOffset;  // added to the position in view space, where +X is right,
                     // +Y up and +Z towards the viewer: for billboards (0)
  vec3s color;       // r, g, b in 0..1, limited to it and stored as they are:
                     // no light, vertex color or opacity is applied (white)
  vec2s uv;          // as Vertex::uv (the vertex's uv, with ENV_MAP too)
};

class VertexShaderContext {
 public:
  const Material &material;
  const mat4f &modelView;  // the current matrix: model to view space (float
                           // in either build: see viewPosition())
  void *const user;        // Shader::user

  // The color the standard vertex stage gives the vertex: lights, material
  // and, where the material says so, the vertex color and the opacity of
  // additive blending
  vec3s shade(const VertexIn &in) const;
  // The texture coordinates the standard vertex stage gives the vertex of a
  // material with MaterialFlags::ENV_MAP
  vec2s environmentUV(const VertexIn &in) const;

  // A position and a normal in view space (the normal of unit length)
#if SHAPOGFX3D_FIXED_POINT
  vec3s viewPosition(const vec3s &p) const;
  vec3s viewNormal(const vec3s &n) const;
#else
  vec3s viewPosition(const vec3s &p) const {
    return modelView.transformPoint(p);
  }
  vec3s viewNormal(const vec3s &n) const {
    return normalize(modelView.transformDir(n));
  }
#endif

  // The tangent of the vertex `index` of the buffer being drawn
  // (VertexBuffer::tangents), in model space, unit length to about 1%; its
  // handedness (+1 or -1) in `*handedness` when that is given. Without
  // tangents, or past their end: {0, 0, 0} and +1.
  vec3s tangent(uint16_t index, scalar *handedness = nullptr) const {
    const PackedTangent *t = buffer_.tangents;
    const bool has = t && index < buffer_.vertexCount;
    if (handedness) *handedness = has && t[index].w < 0 ? scalar(-1) : scalar(1);
    if (!has) return {0, 0, 0};
#if SHAPOGFX3D_FIXED_POINT
    // 1/127 in 16.16: 65536 / 127 = 516.03
    return {scalar::fromRaw(t[index].xyz[0] * 516),
            scalar::fromRaw(t[index].xyz[1] * 516),
            scalar::fromRaw(t[index].xyz[2] * 516)};
#else
    return {(float)t[index].xyz[0] * PACKED_NORMAL_SCALE,
            (float)t[index].xyz[1] * PACKED_NORMAL_SCALE,
            (float)t[index].xyz[2] * PACKED_NORMAL_SCALE};
#endif
  }

  // The lights as set on the renderer: r, g, b; black while disabled
  vec3s parallelLight() const;
  vec3s parallelLightDir() const;  // view space, the way the light travels
  vec3s environmentLight() const;

 private:
  friend class Graphics3D;
  VertexShaderContext(const Graphics3D &gfx, const detail::PrimSetup &setup,
                      const Material &mat, const mat4f &mv, void *u,
                      const VertexBuffer &vb)
      : material(mat),
        modelView(mv),
        user(u),
        gfx_(gfx),
        setup_(setup),
        buffer_(vb) {}
  const Graphics3D &gfx_;
  const detail::PrimSetup &setup_;
  const VertexBuffer &buffer_;
};

// `index` is the index of the vertex in its VertexBuffer. (The shapes of
// Graphics3D, putCube() and the like, use several small buffers.)
using VertexShader = void (*)(const VertexShaderContext &ctx,
                              const VertexIn &in, uint16_t index,
                              VertexOut &out);

// ---------------------------------------------------------------------------
// Span shader

// A run of n pixels on one row and the attributes of the triangle at the
// first of them. The shader may change its copy at will.
struct SpanArgs {
  void *row;           // start of the row (pixel 0) in the render target
  PixelFormat format;  // of the target: RGB565_SWAPPED, RGB565 or RGB444
  BlendMode blend;     // ALPHA where an ARGB4444 texture makes it so
  uint8_t alpha64;     // opacity of the material, 0..64
  uint8_t ctx;         // render context: spans of different ones may be
                       // shaded at the same time
  int x, n;            // first pixel in the row, number of pixels (>= 1)
  int screenX, screenY;  // the first pixel on the screen of the renderer
  // Vertex color 0..255 in 16.16, and its step per pixel
  int32_t r, g, b, dr, dg, db;
  // Texture coordinates in texels, 16.16, and their step per pixel: exact at
  // both ends of the span, linear in between. 0 without a texture, unless
  // ShaderFlags::UV is set. With a texture they are offset by a multiple of
  // its size that differs between triangles, so wrap them.
  int32_t u, v, du, dv;
  // NDC depth, 8.24 (smaller = nearer); 0 in a layer with NO_DEPTH
  int32_t z, dz;
  const Texture *texture;  // nullptr when untextured
  uint8_t log2w, log2h;    // logarithms of the texture's width and height
  void *user;              // Shader::user

  // Drop the first k pixels
  void advance(int k) {
    x += k, screenX += k, n -= k;
    r = step(r, dr, k), g = step(g, dg, k), b = step(b, db, k);
    u = step(u, du, k), v = step(v, dv, k), z = step(z, dz, k);
  }
  // The first k pixels alone
  SpanArgs first(int k) const {
    SpanArgs a = *this;
    a.n = k;
    return a;
  }
  // Use another texture (an enabled format, power-of-two sizes) or none
  void setTexture(const Texture *tex) {
    texture = tex;
    log2w = tex ? (uint8_t)gfx2d::log2Floor(tex->width) : 0;
    log2h = tex ? (uint8_t)gfx2d::log2Floor(tex->height) : 0;
  }
  // One color for all pixels
  void setColor(gfx2d::Color c) {
    r = (int32_t)gfx2d::colorR(c) << 16;
    g = (int32_t)gfx2d::colorG(c) << 16;
    b = (int32_t)gfx2d::colorB(c) << 16;
    dr = dg = db = 0;
  }
  // The vertex color at the first pixel
  gfx2d::Color color() const {
    return gfx2d::makeColor((r >> 16) & 255, (g >> 16) & 255, (b >> 16) & 255);
  }

  // v + d * k, wrapping around like the renderer's own walkers
  static int32_t step(int32_t v, int32_t d, int k) {
    return (int32_t)((uint32_t)v + (uint32_t)d * (uint32_t)k);
  }
};

class SpanShaderContext {
 public:
  // Draw the span the way the renderer does, from what `args` says: the
  // target row and its format, the pixels, color, texture coordinates,
  // texture, blend mode and opacity may all differ from what the shader was
  // given. May be called any number of times, for parts of the span or for
  // several passes over it. Nothing is clipped: x and n must lie in the row.
  void drawStandard(const SpanArgs &args) const;

 private:
  friend class Graphics3D;
  PixelFormat format_;  // of the render target, and its rasterizers
  const void *table_;
};

using SpanShader = void (*)(const SpanShaderContext &ctx, SpanArgs &args);

// ---------------------------------------------------------------------------

namespace ShaderFlags {
// Interpolate the texture coordinates of an untextured material too, for the
// span shader: 1.0 of VertexOut::uv is 65536 of SpanArgs::u, within +-30000,
// and nothing is wrapped. Needs a span shader and SHAPOGFX3D_TEXTURE; costs
// the record of a textured triangle.
constexpr uint32_t UV = 1u << 0;
// Fog (SHAPOGFX3D_FOG) is blended over what the span shader drew, unless
// this is set: for a shader that applies it itself or draws no fog
constexpr uint32_t NO_FOG = 1u << 1;
}  // namespace ShaderFlags

namespace detail {
// Defined by a library whose scalar is the application's: a program that
// defines SHAPOGFX3D_FIXED_POINT differently for the two does not link
#if SHAPOGFX3D_FIXED_POINT
extern const char SCALAR_IS_FIXED_POINT;
#define SHAPOGFX3D_SCALAR_TAG SCALAR_IS_FIXED_POINT
#else
extern const char SCALAR_IS_FLOAT;
#define SHAPOGFX3D_SCALAR_TAG SCALAR_IS_FLOAT
#endif
}  // namespace detail

// Refer to it by Material::shader. Like the material it must stay valid until
// endRender().
struct Shader {
  VertexShader vertex;  // nullptr: the standard vertex stage
  SpanShader span;      // nullptr: the standard rasterizer
  void *user = nullptr;
  uint32_t flags = 0;  // combination of ShaderFlags
  // (not to be set: ties the program to a library with the same scalar)
  const char *scalarTag = &detail::SHAPOGFX3D_SCALAR_TAG;
};

// Span shaders one scene can use. The triangles of any further one are drawn
// by the standard rasterizer (Stats::shadersDropped).
constexpr int SPAN_SHADER_MAX = 7;

// ---------------------------------------------------------------------------
// Depth maps in span shaders (SHAPOGFX3D_DEPTH_MAP)
//
// Which pixels of a span the viewer of a depth map sees, run by run: with the
// map of a light, which pixels it lights. For each pixel the position in the
// map is computed from its screen position and depth (DepthMap::screenToMap,
// a projective map: exact every 16 pixels, linear in between), and its depth
// there is compared with the map's. A shader draws each run with its own
// color (SpanArgs::first(), advance(), drawStandard()).
//
//   DepthMapWalker w(map, args, 64, true);
//   int lit;
//   while (int k = w.next(lit)) {
//     SpanArgs part = args.first(k);
//     ... the color of part from lit (0 .. DepthMapWalker::LIT_MAX) ...
//     ctx.drawStandard(part);
//     args.advance(k);
//   }
class DepthMapWalker {
 public:
  static constexpr int LIT_MAX = 16;

  // bias: added to the map's depth before the comparison (units of 0..65535),
  // against the self-shadowing of surfaces. filter: weigh the 2 x 2 nearest
  // texels by the pixel's position among them (percentage-closer filtering),
  // for edges in LIT_MAX steps instead of whole texels. Pixels outside the
  // map count as seen.
  DepthMapWalker(const DepthMap &map, const SpanArgs &args, int bias,
                 bool filter = false)
      : map_(map), n_(args.n), bias_(bias), filter_(filter) {
    const float *s = map.screenToMap;
    const float sx = (float)args.screenX + 0.5f, sy = (float)args.screenY + 0.5f;
    const float z = (float)args.z * (1.0f / 16777216.0f);
    const float dz = (float)args.dz * (1.0f / 16777216.0f);
    for (int k = 0; k < 4; k++) {
      h0_[k] = s[k] * sx + s[4 + k] * sy + s[8 + k] * z + s[12 + k];
      dh_[k] = s[k] + s[8 + k] * dz;
    }
    i_ = 0;
    chunkEnd_ = 0;
    pending_ = -1;
    uniform_ = -1;
  }

  // The length of the run of pixels from the current one on that share a
  // visibility, which is put in `lit` (0: hidden from the map's viewer, in
  // the shadow .. LIT_MAX: seen, lit); the walker moves past it. 0 at the end
  // of the span.
  int next(int &lit) {
    if (i_ >= n_ && pending_ < 0) return 0;
    const int first = pending_ >= 0 ? pending_ : level();
    pending_ = -1;
    int k = 1;
    while (i_ < n_) {
      if (i_ >= chunkEnd_) startChunk();
      if (uniform_ >= 0) {
        // the rest of a chunk whose pixels are all alike
        if (uniform_ != first) {
          pending_ = uniform_;
          i_++;
          break;
        }
        k += chunkEnd_ - i_;
        i_ = chunkEnd_;
        continue;
      }
      const int l = pixelLevel();
      if (l != first) {
        pending_ = l;
        break;
      }
      k++;
    }
    lit = first;
    return k;
  }

 private:
  static constexpr int CHUNK = 16;
  const DepthMap &map_;
  int n_, bias_;
  bool filter_;
  float h0_[4], dh_[4];
  int i_, chunkEnd_, pending_;
  int uniform_;  // the level of every pixel of the chunk, -1: they differ
  int32_t u_ = 0, v_ = 0, d_ = 0, du_ = 0, dv_ = 0, dd_ = 0;  // 16.16 texels, depth 16.8
  int endAt_ = -1;  // the pixel after the last chunk, and its (u, v, d)
  int32_t endU_ = 0, endV_ = 0, endD_ = 0;

  // (u, v, d) at pixel i, 16.16 / 16.16 / 16.8, limited to a safe range
  void at(int i, int32_t &u, int32_t &v, int32_t &d) const {
    const float fi = (float)i;
    const float w = h0_[3] + dh_[3] * fi;
    if (!(w > 1e-12f)) {
      u = v = -(1 << 30);  // behind the map's viewer: outside
      d = 0;
      return;
    }
    const float k = 1.0f / w;
    auto fit = [](float x, float lim) {
      return x < -lim ? -lim : (x > lim ? lim : x);
    };
    u = (int32_t)(fit((h0_[0] + dh_[0] * fi) * k, 30000.0f) * 65536.0f);
    v = (int32_t)(fit((h0_[1] + dh_[1] * fi) * k, 30000.0f) * 65536.0f);
    d = (int32_t)(fit((h0_[2] + dh_[2] * fi) * k, 65535.0f) * 256.0f);
  }

  // The next CHUNK pixels (fewer at the end) from pixel i_: their steps, and
  // whether the tiles of the map tell the level of all of them at once
  void startChunk() {
    const int e = i_ + CHUNK < n_ ? i_ + CHUNK : n_;
    if (i_ == endAt_) {
      u_ = endU_, v_ = endV_, d_ = endD_;  // where the last chunk ended
    } else {
      at(i_, u_, v_, d_);
    }
    int32_t u1, v1, d1;
    at(e, u1, v1, d1);
    endAt_ = e, endU_ = u1, endV_ = v1, endD_ = d1;
    const int len = e - i_;
    du_ = (int32_t)(((int64_t)u1 - u_) / len);
    dv_ = (int32_t)(((int64_t)v1 - v_) / len);
    dd_ = (d1 - d_) / len;
    chunkEnd_ = e;
    uniform_ = -1;
    if (!map_.tiles) return;
    // The texels the pixels read: those between the ends (where the last
    // pixel is, by the steps), and the next ones with the filter
    const int32_t ul = u_ + du_ * (len - 1), vl = v_ + dv_ * (len - 1);
    const int32_t half = filter_ ? 32768 : 0;
    int tu0 = ((u_ < ul ? u_ : ul) - half) >> 16, tu1 = ((u_ < ul ? ul : u_) - half) >> 16;
    int tv0 = ((v_ < vl ? v_ : vl) - half) >> 16, tv1 = ((v_ < vl ? vl : v_) - half) >> 16;
    if (filter_) tu1++, tv1++;
    const int dl = d_ + dd_ * (len - 1);
    const int pd0 = ((d_ < dl ? d_ : dl) >> 8) - bias_;
    const int pd1 = ((d_ < dl ? dl : d_) >> 8) - bias_;
    const int w = map_.width, h = map_.height;
    if (tu1 < 0 || tv1 < 0 || tu0 >= w || tv0 >= h) {
      uniform_ = LIT_MAX;  // all outside: seen
      return;
    }
    const bool inside = tu0 >= 0 && tv0 >= 0 && tu1 < w && tv1 < h;
    tu0 = tu0 < 0 ? 0 : tu0, tv0 = tv0 < 0 ? 0 : tv0;
    tu1 = tu1 >= w ? w - 1 : tu1, tv1 = tv1 >= h ? h - 1 : tv1;
    constexpr int T = DepthMap::TILE;
    const int cols = map_.tileColumns();
    int lo = 0xFFFF, hi = 0;
    for (int ty = tv0 / T; ty <= tv1 / T; ty++) {
      const uint16_t *t = map_.tiles + (size_t)ty * cols * 2;
      for (int tx = tu0 / T; tx <= tu1 / T; tx++) {
        lo = t[tx * 2] < lo ? t[tx * 2] : lo;
        hi = t[tx * 2 + 1] > hi ? t[tx * 2 + 1] : hi;
      }
    }
    if (pd1 <= lo) uniform_ = LIT_MAX;           // every texel behind them
    else if (inside && pd0 > hi) uniform_ = 0;   // every texel in front
  }

  // The visibility of the current pixel, then the next one
  int level() {
    if (i_ >= chunkEnd_) startChunk();
    if (uniform_ >= 0) {
      i_++;
      return uniform_;
    }
    return pixelLevel();
  }
  // The same in a chunk whose pixels differ
  int pixelLevel() {
    const int pd = (d_ >> 8) - bias_;
    int l;
    if (!filter_) {
      l = seen(u_ >> 16, v_ >> 16, pd) ? LIT_MAX : 0;
    } else {
      const int32_t u = u_ - 32768, v = v_ - 32768;
      const int tu = u >> 16, tv = v >> 16;
      const int fu = (u >> 12) & 15, fv = (v >> 12) & 15;
      const int s00 = seen(tu, tv, pd), s10 = seen(tu + 1, tv, pd);
      const int s01 = seen(tu, tv + 1, pd), s11 = seen(tu + 1, tv + 1, pd);
      const int top = s00 * (16 - fu) + s10 * fu;
      const int bot = s01 * (16 - fu) + s11 * fu;
      l = (top * (16 - fv) + bot * fv + 8) >> 4;  // 0..16
    }
    i_++;
    u_ += du_, v_ += dv_, d_ += dd_;
    return l;
  }

  // Texel (tu, tv) does not hide depth pd
  int seen(int tu, int tv, int pd) const {
    if ((unsigned)tu >= (unsigned)map_.width ||
        (unsigned)tv >= (unsigned)map_.height)
      return 1;
    return pd <= (int)map_.pixels[(size_t)tv * map_.width + tu] ? 1 : 0;
  }
};

// ---------------------------------------------------------------------------
// Pixel access for span shaders
//
// These take any format and check it per pixel. A loop that should be fast
// knows its target and works on the row itself: through a pixel cursor of
// gfx2d (`FormatTraits<F>::Cursor`, initialized with args.row and args.x) or,
// in a 16-bit format, on (uint16_t *)args.row + args.x.

// The texel at (u, v), 16.16 texels, wrapped. args.texture must not be null.
static inline gfx2d::Color texelAt(const SpanArgs &args, int32_t u, int32_t v) {
  const Texture &t = *args.texture;
  const uint32_t tu = (uint32_t)(u >> 16) & ((1u << args.log2w) - 1);
  const uint32_t tv = (uint32_t)(v >> 16) & ((1u << args.log2h) - 1);
  const uint8_t *row = (const uint8_t *)t.pixels + (size_t)tv * t.stride;
  switch (t.format) {
    case PixelFormat::GRAY1:
      return gfx2d::gray1ToColor((row[tu >> 3] >> (7u - (tu & 7u))) & 1u);
    case PixelFormat::RGB444: {
      const uint8_t *p = row + (tu >> 1) * 3 + (tu & 1u);
      return gfx2d::rgb444ToColor(
          (uint16_t)((tu & 1u) ? ((p[0] & 0x0Fu) << 8) | p[1]
                               : ((uint32_t)p[0] << 4) | (p[1] >> 4)));
    }
    case PixelFormat::ARGB4444:
      return gfx2d::argb4444ToColor(((const uint16_t *)row)[tu]);
    case PixelFormat::RGB565_SWAPPED:
      return gfx2d::rgb565ToColor(gfx2d::bswap16(((const uint16_t *)row)[tu]));
    default: return gfx2d::rgb565ToColor(((const uint16_t *)row)[tu]);
  }
}

namespace detail {
template <PixelFormat F>
static inline typename gfx2d::FormatTraits<F>::Cursor spanCursor(
    const SpanArgs &args, int i) {
  typename gfx2d::FormatTraits<F>::Cursor cur;
  cur.init(args.row, args.x + i);
  return cur;
}
}  // namespace detail

// Pixel i (0 .. n - 1) of the span, as it stands in the target
static inline gfx2d::Color readPixel(const SpanArgs &args, int i) {
  switch (args.format) {
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case PixelFormat::RGB565_SWAPPED:
      return gfx2d::rgb565ToColor((uint16_t)
          detail::spanCursor<PixelFormat::RGB565_SWAPPED>(args, i).read());
#endif
#if SHAPOGFX_FORMAT_RGB565
    case PixelFormat::RGB565:
      return gfx2d::rgb565ToColor(
          (uint16_t)detail::spanCursor<PixelFormat::RGB565>(args, i).read());
#endif
#if SHAPOGFX_FORMAT_RGB444
    case PixelFormat::RGB444:
      return gfx2d::rgb444ToColor(
          (uint16_t)detail::spanCursor<PixelFormat::RGB444>(args, i).read());
#endif
    default: (void)i; return 0;
  }
}
static inline void writePixel(const SpanArgs &args, int i, gfx2d::Color c) {
  switch (args.format) {
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case PixelFormat::RGB565_SWAPPED:
      detail::spanCursor<PixelFormat::RGB565_SWAPPED>(args, i).write(
          gfx2d::colorToRgb565(c));
      break;
#endif
#if SHAPOGFX_FORMAT_RGB565
    case PixelFormat::RGB565:
      detail::spanCursor<PixelFormat::RGB565>(args, i).write(
          gfx2d::colorToRgb565(c));
      break;
#endif
#if SHAPOGFX_FORMAT_RGB444
    case PixelFormat::RGB444:
      detail::spanCursor<PixelFormat::RGB444>(args, i).write(
          gfx2d::colorToRgb444(c));
      break;
#endif
    default: (void)i, (void)c; break;
  }
}

}  // namespace shapoco::gfx3d

#endif
