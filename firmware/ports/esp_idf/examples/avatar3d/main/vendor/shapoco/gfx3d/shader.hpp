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

#include "shapoco/gfx3d/gfx3d.hpp"

namespace shapoco::gfx3d {

// ---------------------------------------------------------------------------
// Vertex shader

// What a vertex shader decides. It starts out as given in parentheses.
struct VertexOut {
  vec3f position;    // model space; transformed and projected by the renderer
                     // (the vertex's position)
  vec3f viewOffset;  // added to the position in view space, where +X is right,
                     // +Y up and +Z towards the viewer: for billboards (0)
  vec3f color;       // r, g, b in 0..1, limited to it and stored as they are:
                     // no light, vertex color or opacity is applied (white)
  vec2f uv;          // as Vertex::uv (the vertex's uv, with ENV_MAP too)
};

class VertexShaderContext {
 public:
  const Material &material;
  const mat4f &modelView;  // the current matrix: model to view space
  void *const user;        // Shader::user

  // The color the standard vertex stage gives the vertex: lights, material
  // and, where the material says so, the vertex color and the opacity of
  // additive blending
  vec3f shade(const Vertex &in) const;
  // The texture coordinates the standard vertex stage gives the vertex of a
  // material with MaterialFlags::ENV_MAP
  vec2f environmentUV(const Vertex &in) const;

  vec3f viewPosition(const vec3f &p) const {
    return modelView.transformPoint(p);
  }
  vec3f viewNormal(const vec3f &n) const {
    return normalize(modelView.transformDir(n));
  }

  // The tangent of the vertex `index` of the buffer being drawn
  // (VertexBuffer::tangents), in model space, unit length to about 1%; its
  // handedness (+1 or -1) in `*handedness` when that is given. Without
  // tangents, or past their end: {0, 0, 0} and +1.
  vec3f tangent(uint16_t index, float *handedness = nullptr) const {
    const PackedTangent *t = buffer_.tangents;
    const bool has = t && index < buffer_.vertexCount;
    if (handedness) *handedness = has && t[index].w < 0 ? -1.0f : 1.0f;
    if (!has) return {0, 0, 0};
    return {(float)t[index].xyz[0] * PACKED_NORMAL_SCALE,
            (float)t[index].xyz[1] * PACKED_NORMAL_SCALE,
            (float)t[index].xyz[2] * PACKED_NORMAL_SCALE};
  }

  // The lights as set on the renderer; black while disabled
  colorf parallelLight() const;
  vec3f parallelLightDir() const;  // view space, the way the light travels
  colorf environmentLight() const;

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
using VertexShader = void (*)(const VertexShaderContext &ctx, const Vertex &in,
                              uint16_t index, VertexOut &out);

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
}  // namespace ShaderFlags

// Refer to it by Material::shader. Like the material it must stay valid until
// endRender().
struct Shader {
  VertexShader vertex;  // nullptr: the standard vertex stage
  SpanShader span;      // nullptr: the standard rasterizer
  void *user = nullptr;
  uint32_t flags = 0;  // combination of ShaderFlags
};

// Span shaders one scene can use. The triangles of any further one are drawn
// by the standard rasterizer (Stats::shadersDropped).
constexpr int SPAN_SHADER_MAX = 7;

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
