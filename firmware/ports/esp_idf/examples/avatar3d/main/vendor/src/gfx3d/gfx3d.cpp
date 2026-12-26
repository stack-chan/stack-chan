#include "shapoco/gfx3d/gfx3d.hpp"
#include "shapoco/gfx2d/fixed.hpp"
#include "shapoco/gfx3d/shader.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>
#include <type_traits>

// Perspective correction of texture coordinates:
//   0: none (affine interpolation everywhere)
//   1: vertical only (default). (u/w, v/w, 1/w) are interpolated along the
//      triangle plane and divided at the two end points of each span, so the
//      end points are exact and the span interior is affine. Costs one float
//      divide per span. Exact for horizontal surfaces seen by a camera without
//      roll.
//   2: full. (u/w, v/w, 1/w) are interpolated across the span and divided
//      every SHAPOGFX3D_PERSPECTIVE_STEP pixels; the texture coordinates are
//      interpolated linearly in between.
#ifndef SHAPOGFX3D_CORRECT_PERSPECTIVE
#define SHAPOGFX3D_CORRECT_PERSPECTIVE 1
#endif

// Level 2: pixels between two exact evaluations of (u, v). Power of two.
#ifndef SHAPOGFX3D_PERSPECTIVE_STEP
#define SHAPOGFX3D_PERSPECTIVE_STEP 16
#endif

// Pixels between two updates of the vertex color that modulates the texels of
// a textured, smoothly shaded span (a power of two, 1..16). 1 updates it on
// every pixel; 4 saves a few instructions per pixel and keeps the color of a
// group of 4 pixels constant, which is invisible unless the color changes by
// a whole shade within 4 pixels. The default is 4 on the RP2040 / RP2350
// and 1 elsewhere.
#include "../common/arch_detect.hpp"
#ifndef SHAPOGFX3D_GOURAUD_STEP
#if defined(SHAPOGFX_ARCH_RP2)
#define SHAPOGFX3D_GOURAUD_STEP 4
#else
#define SHAPOGFX3D_GOURAUD_STEP 1
#endif
#endif

#if SHAPOGFX3D_ENV_MAP_DISC
#pragma message( \
    "SHAPOGFX3D_ENV_MAP_DISC is deprecated and will be removed: convert the environment maps with bin/envmap2equirect")
#endif

// Optional features. Turning one off removes its code from the renderer and
// shrinks the per-triangle and per-span working memory, so the same arena
// holds more geometry. Like the perspective options above these are read by
// this file only and change no public type, so translation units cannot
// disagree about them.
//
//   SHAPOGFX3D_TEXTURE  0: no texture and no environment mapping.
//                          Material::texture and the TEXTURE / ENV_MAP flags
//                          are then ignored at run time, like a texture in a
//                          disabled pixel format.
//   SHAPOGFX3D_GOURAUD  0: flat shading. A triangle takes the color of its
//                          first vertex instead of interpolating the three,
//                          so smoothly shaded surfaces become faceted.
//   SHAPOGFX3D_BLEND    0: no translucency. Everything is drawn opaque; the
//                          material's blend mode and the alpha of an ARGB4444
//                          texture are ignored.
//   SHAPOGFX3D_LINES    0: LINES / LINE_STRIP / LINE_LOOP are ignored, so
//                          putLine() and putWireCube() draw nothing.
//   SHAPOGFX3D_POINTS   0: POINTS primitives are ignored.
//   SHAPOGFX3D_SHADER   1: custom shaders (shader.hpp). Off by default, and
//                          Material::shader is then ignored.
#ifndef SHAPOGFX3D_TEXTURE
#define SHAPOGFX3D_TEXTURE 1
#endif
#ifndef SHAPOGFX3D_GOURAUD
#define SHAPOGFX3D_GOURAUD 1
#endif
#ifndef SHAPOGFX3D_BLEND
#define SHAPOGFX3D_BLEND 1
#endif
#ifndef SHAPOGFX3D_LINES
#define SHAPOGFX3D_LINES 1
#endif
#ifndef SHAPOGFX3D_POINTS
#define SHAPOGFX3D_POINTS 1
#endif
#ifndef SHAPOGFX3D_SHADER
#define SHAPOGFX3D_SHADER 0
#endif
//   SHAPOGFX3D_FOG           1: fog (enableFog()). Off by default.
//   SHAPOGFX3D_DEPTH_OUTPUT  1: depth output of render() (DepthOutput). Off by
//                               default.
//   SHAPOGFX3D_DEPTH_MAP     1: depth maps drawn while the scene is built
//                               (beginDepthMap()). Off by default.
#ifndef SHAPOGFX3D_FOG
#define SHAPOGFX3D_FOG 0
#endif
#ifndef SHAPOGFX3D_DEPTH_OUTPUT
#define SHAPOGFX3D_DEPTH_OUTPUT 0
#endif
#ifndef SHAPOGFX3D_DEPTH_MAP
#define SHAPOGFX3D_DEPTH_MAP 0
#endif
//   SHAPOGFX3D_SKIN          1: skinning (Graphics3D::setSkin(),
//                               VertexBuffer::weights). Off by default:
//                               skinned buffers are then drawn as stored.
//   SHAPOGFX3D_SKIN_JOINTS   joint matrices of setSkin() that are used (the
//                            fixed-point stage keeps a copy of them in the
//                            arena, 48 bytes each)
#ifndef SHAPOGFX3D_SKIN
#define SHAPOGFX3D_SKIN 0
#endif
#ifndef SHAPOGFX3D_SKIN_JOINTS
#define SHAPOGFX3D_SKIN_JOINTS 64
#endif
// Spans that bring their attributes with them (AttrSpan): drawn by shaders
// and by fog, which changes the colors of a span
#if SHAPOGFX3D_SHADER || SHAPOGFX3D_FOG
#define SHAPOGFX3D_ATTR_SPAN 1
#else
#define SHAPOGFX3D_ATTR_SPAN 0
#endif

// Fixed part of the arena: the matrix stack of pushState(), the direct-mapped
// cache of transformed vertices (a power of two; a smaller cache costs
// re-transformed vertices, never correctness) and the layer table.
#ifndef SHAPOGFX3D_STACK_DEPTH
#define SHAPOGFX3D_STACK_DEPTH 16
#endif
#ifndef SHAPOGFX3D_VCACHE_SIZE
#define SHAPOGFX3D_VCACHE_SIZE 64
#endif
#ifndef SHAPOGFX3D_LAYER_MAX
#define SHAPOGFX3D_LAYER_MAX 8
#endif

// Perspective correction only exists where there are texture coordinates
#if SHAPOGFX3D_TEXTURE
#define SHAPOGFX3D_PERSPECTIVE SHAPOGFX3D_CORRECT_PERSPECTIVE
#else
#define SHAPOGFX3D_PERSPECTIVE 0
#endif

// Points and lines share their vertex stage and their span builder
#if SHAPOGFX3D_LINES || SHAPOGFX3D_POINTS
#define SHAPOGFX3D_UNLIT 1
#else
#define SHAPOGFX3D_UNLIT 0
#endif

// Fixed-point vertex stage and primitive setup, for cores without an FPU.
// The public API is unchanged -- positions, matrices and materials stay
// float -- but the current matrix and the projection are converted to fixed
// point once when they change, a vertex once when it is fetched, and
// everything from there to the primitive records is integer arithmetic:
// 32x32 -> 64 multiplies and a normalized-reciprocal division (one 32-bit
// hardware division for a 16-bit reciprocal, see Rcp). The records and
// everything after them (render()) are the same in both builds and integer
// only.
//
// Limits that the float path does not have: view-space coordinates within
// +-32767 model units, rotation and scale entries of the current matrix
// within +-2048, screen coordinates clamped to the guard band (+-8191 pixels;
// a triangle with a vertex beyond it bends where it crosses the screen, where
// the float path clips it exactly), texture coordinates within +-30000
// texels. Pictures are not pixel-identical to the float path: expect a few
// pixels per thousand to differ along edges.
#ifndef SHAPOGFX3D_FIXED_POINT
#define SHAPOGFX3D_FIXED_POINT 0
#endif

// Depth resolution of the records: 32 bits (8.24 fixed point, the default) or
// 16 bits (a 2.14 value evaluated in 1.15, 8 bytes instead of 12 per record
// with depth). With 16 bits
// the depth gradient is quantized to 2^-15 NDC per pixel, which can shift a
// depth by up to 0.06 NDC across a span of 2000 pixels: surfaces that cross
// far from the camera may then swap where they meet.
#ifndef SHAPOGFX3D_DEPTH_BITS
#define SHAPOGFX3D_DEPTH_BITS 32
#endif
static_assert(SHAPOGFX3D_DEPTH_BITS == 32 || SHAPOGFX3D_DEPTH_BITS == 16,
              "SHAPOGFX3D_DEPTH_BITS must be 32 or 16");

// Compact primitive records: 0 (off), 1 or 2. At level 1 the gradients of
// the depth plane (with 32-bit depth) and of the texture planes are stored
// in 16 bits with a shift per record, which takes 4 bytes from a record with
// depth and 12 from a textured one; the planes are made exact at a column of
// the screen, so the rounding shifts a plane by a few hundredths of a pixel
// at most.
#ifndef SHAPOGFX3D_COMPACT_RECORDS
#define SHAPOGFX3D_COMPACT_RECORDS 0
#endif
static_assert(SHAPOGFX3D_COMPACT_RECORDS >= 0 &&
                  SHAPOGFX3D_COMPACT_RECORDS <= 2,
              "SHAPOGFX3D_COMPACT_RECORDS must be 0, 1 or 2");
#define SHAPOGFX3D_COMPACT_Z \
  (SHAPOGFX3D_COMPACT_RECORDS >= 1 && SHAPOGFX3D_DEPTH_BITS == 32)
#define SHAPOGFX3D_COMPACT_TEX (SHAPOGFX3D_COMPACT_RECORDS >= 1)

// Attribute put on the rasterization side -- render() and everything it
// calls per span -- so that a platform can place just that code somewhere
// fast. About 14 KB on a Cortex-M0+. The Pico SDK keeps .time_critical.*
// sections in RAM, so there
//   -DSHAPOGFX3D_HOT_ATTR='__attribute__((section(".time_critical.gfx3d")))'
// takes the span loops out of the XIP flash cache. The per-span functions
// are templates, which need SHAPOGFX3D_HOT_INSTANTIATE=1 as well (see the
// explicit instantiations next to the rasterizer tables).
#ifndef SHAPOGFX3D_HOT_ATTR
#define SHAPOGFX3D_HOT_ATTR
#endif
// Architecture hooks (SHAPOGFX3D_RP2_INTERP is decided there)
#include "../common/intmath.hpp"
#include "../common/pie.hpp"
#include "arch/arch.hpp"

namespace shapoco::gfx3d {

// ---------------------------------------------------------------------------
// Internal data structures
//
// Vertex processing (transform, lighting, projection) and primitive setup
// are done in float, or in fixed point with SHAPOGFX3D_FIXED_POINT. Either
// way a primitive ends up as a record of integers: its edges, and each
// attribute as a plane (a linear function of the pixel position). From there
// on -- building the spans of a scanline, resolving their overlaps and
// rasterizing them -- one implementation serves both builds, and it uses
// 32-bit integer arithmetic only.

namespace detail {

static constexpr int FIX_SHIFT = 16;
[[maybe_unused]] static constexpr float FIX_ONE = 65536.0f;

static constexpr int PERSPECTIVE_STEP = SHAPOGFX3D_PERSPECTIVE_STEP;
static_assert(PERSPECTIVE_STEP >= 2 &&
                  (PERSPECTIVE_STEP & (PERSPECTIVE_STEP - 1)) == 0,
              "SHAPOGFX3D_PERSPECTIVE_STEP must be a power of two");
static constexpr int GOURAUD_STEP = SHAPOGFX3D_GOURAUD_STEP;
static_assert(GOURAUD_STEP >= 1 && GOURAUD_STEP <= 16 &&
                  (GOURAUD_STEP & (GOURAUD_STEP - 1)) == 0,
              "SHAPOGFX3D_GOURAUD_STEP must be a power of two up to 16");

// Screen coordinates as stored (SHAPOGFX_COORD_BITS): a pixel position on
// the screen, and one that may be negative (clipped values, differences)
static constexpr int COORD_BITS = SHAPOGFX_COORD_BITS;
using ucoord_t = std::conditional_t<(COORD_BITS <= 8), uint8_t, uint16_t>;
using coord_t = std::conditional_t<(COORD_BITS <= 7), int8_t, int16_t>;

// Formats of the records, shared by both builds: screen coordinates 16.16 px,
// depth 8.24 (NDC; smaller = nearer), colors 8.16 (0..255), texture
// coordinates 16.16 texels. With perspective correction, 1/w is scaled per
// primitive by a power of two that puts its largest vertex value into
// [2^IW_NORM, 2^(IW_NORM + 1)) -- the scale cancels in u = (u/w) / (1/w) --
// and u/w is stored as u (16.16) x that scaled 1/w / 2^UW_SHIFT.
static constexpr int FP_SHIFT = 16;
static constexpr int32_t FP_HALF = 1 << 15;
// Guard band of the screen coordinates: at least twice the largest screen,
// and no more than 16.16 can hold
static constexpr int32_t SCREEN_MAX = (COORD_BITS <= 12 ? 8191 : 32767)
                                      << FP_SHIFT;
static constexpr int32_t SLOPE_MAX = INT32_MAX;  // |edge slope|, 16.16 px/row
static constexpr int Z_SHIFT = 24;
static constexpr float Z_ONE_F = 16777216.0f;  // 1.0 of an 8.24 depth
static constexpr int32_t Z_MAX_FP = 120 << Z_SHIFT;
[[maybe_unused]] static constexpr int32_t COLOR_MAX_FP = 255 << FIX_SHIFT;
[[maybe_unused]] static constexpr int32_t TEX_MAX_FP = 30000 << FIX_SHIFT;
[[maybe_unused]] static constexpr int IW_NORM = 28;
[[maybe_unused]] static constexpr int UW_SHIFT = 30;

#if SHAPOGFX3D_FIXED_POINT
// Formats of the fixed-point vertex stage: screen and view-space coordinates
// 16.16 (pixels, model units), vertex colors 8.8 (0..255), 1/w Q26, depth
// 8.24, matrix entries Q18, normals Q15, the light direction in model space
// Q24.
static constexpr int COLOR_SHIFT = 8;
static constexpr int32_t COLOR_MAX = 255 << COLOR_SHIFT;
static constexpr int IW_SHIFT = 26;
static constexpr int MAT_SHIFT = 18;
static constexpr int NORMAL_SHIFT = 15;
static constexpr int LIGHT_SHIFT = 24;

#else
static constexpr float Z_ONE = 16777216.0f;  // 8.24 fixed point depth
#endif

// The numbers of the vertex stage, by what they hold: floats, or with
// SHAPOGFX3D_FIXED_POINT fixed-point values in the formats above. What the
// two builds do differently with them is in the functions that follow the
// fixed-point helpers below (color8(), recordDepth(), ...) and in
// Graphics3D::project(); the structures and the code that only adds,
// compares and passes them on are the same.
#if SHAPOGFX3D_FIXED_POINT
template <int S>
using fx = gfx2d::fixed<int32_t, S>;
using view_t = fx<FP_SHIFT>;       // view space, model units
using screen_t = fx<FP_SHIFT>;     // pixels
using depth_t = fx<Z_SHIFT>;       // NDC depth (smaller = nearer)
using texel_t = fx<FP_SHIFT>;      // texels
using vcolor_t = fx<COLOR_SHIFT>;  // a channel of a vertex color, 0..255
using invw_t = fx<IW_SHIFT>;       // 1 / w
using fraction_t = fx<FP_SHIFT>;   // 0..1 along a clipped segment
struct ViewPos {
  view_t x, y, z;
};
#else
using view_t = float;
using screen_t = float;
using depth_t = float;
using texel_t = float;
using vcolor_t = float;
using invw_t = float;
using fraction_t = float;
// (a vec3f, under the name the header declares)
struct ViewPos : vec3f {
  ViewPos() = default;
  ViewPos(const vec3f &v) : vec3f(v) {}
};
#endif

// A vertex after lighting and projection
struct ShadedVertex {
  screen_t sx, sy;
  depth_t z;
  invw_t invW;
#if SHAPOGFX3D_TEXTURE
  texel_t u, v;
#endif
  vcolor_t r, g, b;  // (pre-multiplied by opacity for additive blending)
};

// Where a vertex lies, for culling triangles (CachedVertex::outside)
namespace Outside {
enum : uint8_t {
  LEFT = 1 << 0,
  RIGHT = 1 << 1,
  ABOVE = 1 << 2,
  BELOW = 1 << 3,
  SCREEN = LEFT | RIGHT | ABOVE | BELOW,
  GUARD_BAND = 1 << 4,  // too far for the setup: the triangle is clipped
  UNKNOWN = 1 << 7,     // finishVertex() has not been called yet
};
}  // namespace Outside

// Linear function of the pixel position, held as its value at the center of
// the record's reference pixel (TriHead::xa, yMin) and its per-pixel
// gradients, all in the attribute's own format. at() takes the offset of a
// pixel from the reference pixel and evaluates in wrapping 32-bit
// arithmetic: the true value at any pixel a primitive covers lies within the
// range of its vertex values, so the sum is right even where a product
// wraps. (A plane whose gradients would not fit their format is stored
// constant instead, see PlaneSet.)
struct Plane {
  int32_t a0, dx, dy;
  int32_t at(int ox, int oy) const {
    return (int32_t)((uint32_t)a0 + (uint32_t)dx * (uint32_t)ox +
                     (uint32_t)dy * (uint32_t)oy);
  }
};

// Texture format of a triangle; selects the rasterizer together with the blend
// mode and the flat flag: rasterFn = tex * 6 + blend * 2 + flat
enum class TexFmt : uint8_t {
  NONE = 0,
#if SHAPOGFX3D_TEXTURE
  GRAY1,
  RGB444,
  ARGB4444,
  RGB565_SWAPPED,
  RGB565,
#endif
  COUNT
};
static constexpr int RASTER_PER_TEX = 6;  // blend modes (3) x flat (2)

namespace TriFlags {
constexpr uint8_t FLAT =
    1u << 0;  // all three vertex colors are equal (no color interpolation)
constexpr uint8_t TEX = 1u << 1;     // the record has texture coordinates
constexpr uint8_t OPAQUE = 1u << 2;  // opaque (BlendMode::NONE)
[[maybe_unused]] constexpr uint8_t LINE =
    1u << 3;  // line segment [0] -> [1] (see makeLineSpan)
[[maybe_unused]] constexpr uint8_t POINT =
    1u << 4;  // point: sx/sy[0] = top-left pixel, slope[0] = size
constexpr uint8_t LEFT_LONG =
    1u << 5;  // triangles: the long edge (top->bottom) is on the left
[[maybe_unused]] constexpr uint8_t STEEP = 1u << 6;  // lines: |dy| >= |dx|
}  // namespace TriFlags

// Layer of a primitive, as stored in its record and in its spans: the index of
// the layer, or'ed with NO_DEPTH when the layer carries no depth plane.
// Spans are built in layer order, so a span whose layer byte differs from
// another one's belongs to a later layer and is therefore the nearer one.
namespace LayerId {
constexpr uint8_t INDEX = 0x7F;
constexpr uint8_t NO_DEPTH = 0x80;
}  // namespace LayerId

// Geometry of a primitive, in 16.16 px.
//
// Triangle: the x of each edge at the center of the first row it is used on,
// and its step per row. [0] top -> middle, from row yMin; [1] middle ->
// bottom, from row yMid; [2] top -> bottom (the long edge), from row yMin.
// The x of an edge on a row it covers is within the guard band, so it is
// evaluated in wrapping 32-bit arithmetic like a plane.
struct TriGeo {
  int32_t x[3];
  int32_t slope[3];
};
// Line segment a -> b, ay <= by. dxdy is the x step per row; xRef is the x at
// the center of row floor(ay) for a steep line and at y = floor(ay) + 1 for a
// shallow one (see makeLineSpan()).
struct LineGeo {
  int32_t ax, ay, bx, by;
  int32_t dxdy, xRef;
};
// Point: the leftmost column and the size of the square in pixels
struct PointGeo {
  int32_t x0, size;
};

#if SHAPOGFX3D_COMPACT_RECORDS >= 2
// The same in 18 bytes (compact records, level 2), as the members gw (three
// words) and gm (three 16-bit values) of the header -- not a struct, which
// would be padded to 20 bytes. A slope or dxdy is a mantissa m << an exponent kept in
// the 5 low bits of a word (below 2^-11 px of the x stored there), and the
// 16 high bits of w[2] are always the reference column of the planes
// (refColumn()):
// - triangle: gw[k] = the x of edge k as in TriGeo with its exponent,
//   gm[k] = its mantissa (TriGeo's slope, rounded to 16 significant bits)
// - line: gw[0] = ax with the exponent of dxdy, gw[1] = bx, gm[0] = dxdy's
//   mantissa, gm[1] and gm[2] = the rows of ay and by, and the 16 low bits
//   of gw[2] their fractions in 1/256 px (ay in the low byte); xRef is
//   computed from these when a span is built
// - point: gw[0] = x0, gw[1] = size, gw[2] = x0 << 16
#endif

// A triangle, line or point after setup.
//
// Only the attributes a primitive actually has are stored, so a record is 44
// to 112 bytes instead of always 112 (32-bit target, perspective level 1).
// Every record starts with the same header, which is all the sort, the
// scanline buckets and the span builders need; the optional parts follow in
// a fixed order and are reached through the record type, which the
// rasterizer and fragNearer() recover from the header.
struct TriHead {
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  int32_t gw[3];  // geometry, see above
  int16_t gm[3];
#else
  union {
    TriGeo tri;
    LineGeo line;
    PointGeo point;
  } geo;
#endif
  int16_t sortKey;     // ascending = farther first (see sortKeyOf())
  coord_t yMin, yMax;  // range of scanlines crossed (inclusive), on screen
  coord_t yMid;        // triangles: first row of edge [1]
#if SHAPOGFX3D_COMPACT_RECORDS < 2
  int16_t xa;  // column of the planes' reference pixel (row: yMin)
#endif
  uint8_t flags;       // TriFlags
  uint8_t alpha64;     // opacity (0..64)
  uint8_t rasterFn;    // index of the rasterizer (tex * 6 + blend * 2 + flat)
  uint8_t layer;       // LayerId
#if SHAPOGFX3D_SHADER
  uint8_t shader;  // span shader: index into Graphics3D::shaders_ + 1, or 0
                   // (in what is padding otherwise)
#endif
};
#if SHAPOGFX3D_SHADER
static_assert(sizeof(TriHead) == (offsetof(TriHead, shader) + 3) / 4 * 4,
              "the shader handle must not make the records larger");
#endif

// Column of the planes' reference pixel (row: yMin)
static inline int refColumn(const TriHead &h) {
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  return h.gw[2] >> 16;
#else
  return h.xa;
#endif
}

#if SHAPOGFX3D_COMPACT_RECORDS >= 2
// A slope or gradient s (16.16, any value) as mantissa << exponent: the
// smallest exponent (0..17) that brings the rounded mantissa into 16 bits
static inline int slopeExponent(int32_t s) {
  const uint32_t m = s < 0 ? 0u - (uint32_t)s : (uint32_t)s;
  if (m <= 32767u) return 0;
  int e = 17 - __builtin_clz(m);
  if (((m >> (e - 1)) + 1) >> 1 > 32767u) e++;
  return e;
}
static inline int16_t slopeMantissa(int32_t s, int e) {
  if (e == 0) return (int16_t)s;
  const int32_t q = ((s >> (e - 1)) + 1) >> 1;
  return (int16_t)(q > 32767 ? 32767 : q);  // INT32_MIN >> 17: fits
}
#endif

// Optional parts of a record, in this order. The two "absent" types differ so
// that a record can leave out both.
struct PartNoZ {};
struct PartNoTex {};
struct PartZ {
#if SHAPOGFX3D_DEPTH_BITS == 16
  // NDC depth: the value at the reference pixel in 2.14 (the reference pixel
  // may lie just outside the primitive, beyond -1..1) and the gradients in
  // 1.(15 + zsh), the shift chosen per record so that the larger gradient
  // uses the 16 bits; evaluated in 1.15 (see depthAt())
  int16_t z0, zdx, zdy;
  uint8_t zsh;  // 0..14
#elif SHAPOGFX3D_COMPACT_Z
  // NDC depth 8.24: the value at the reference pixel with the shift of the
  // gradients (0..15) in its 4 low bits, and the gradients >> that shift
  // (see packDepth() and depthAt())
  int32_t z0;
  int16_t zdx, zdy;
#else
  Plane z;  // NDC depth, 8.24
#endif
};
// Vertex colors: the values at the reference pixel in 10.6 (0..255 plus the
// margin of a reference pixel next to the primitive) and the gradients in
// 8.8, evaluated in 8.8 (see colorAt()). Gradients beyond +-127 per pixel do
// not fit; such a primitive (a sliver) is stored flat instead.
struct PartSmooth {
  int16_t c0[3];  // r, g, b
  int16_t dx[3], dy[3];
};
struct PartFlat {
  uint8_t r, g, b;  // one color for the whole primitive (0..255)
};
// The texture's sizes are kept as their logarithms (setup computes them once
// per primitive; the walkers need them per span): width and height are
// rounded down to a power of two, and log2s is the logarithm of the stride
// where the SIO interpolator of the RP2 can walk the texture (a power of two
// up to 2^16 bytes, at least 2 texels each way), else TEX_NO_INTERP.
//
// The planes are (u/w, v/w, 1/w) with perspective correction (see IW_NORM),
// else (u, v) in 16.16 texels; texAt() and texDx() evaluate them in either
// record format.
static constexpr int TEX_PLANES = SHAPOGFX3D_PERSPECTIVE >= 1 ? 3 : 2;
struct PartTex {
  const Texture *tex;
#if SHAPOGFX3D_COMPACT_TEX
  // The values at the reference pixel and the gradients >> a shift per
  // plane (u in the low 4 bits of shUV, v in the high ones); the logarithms
  // of width (low 4 bits) and height share log2wh
  int32_t a0[TEX_PLANES];
  int16_t dx[TEX_PLANES], dy[TEX_PLANES];
  uint8_t log2wh, log2s;
  uint8_t shUV, shW;
#else
  Plane p[TEX_PLANES];
  uint8_t log2w, log2h, log2s;
#endif
};
static constexpr uint8_t TEX_NO_INTERP = 0xFF;

#if SHAPOGFX3D_COMPACT_TEX
static inline int texShift(const PartTex &t, int k) {
  return k == 0 ? (t.shUV & 15) : (k == 1 ? (t.shUV >> 4) : t.shW);
}
static inline int texLog2W(const PartTex &t) { return t.log2wh & 15; }
static inline int texLog2H(const PartTex &t) { return t.log2wh >> 4; }
// Gradient along x of texture plane k
static inline int32_t texDx(const PartTex &t, int k) {
  return (int32_t)((uint32_t)(int32_t)t.dx[k] << texShift(t, k));
}
// Value of texture plane k at offset (ox, oy) from the reference pixel
static inline int32_t texAt(const PartTex &t, int k, int ox, int oy) {
  const uint32_t d = (uint32_t)(int32_t)t.dx[k] * (uint32_t)ox +
                     (uint32_t)(int32_t)t.dy[k] * (uint32_t)oy;
  return (int32_t)((uint32_t)t.a0[k] + (d << texShift(t, k)));
}
#else
static inline int texLog2W(const PartTex &t) { return t.log2w; }
static inline int texLog2H(const PartTex &t) { return t.log2h; }
static inline int32_t texDx(const PartTex &t, int k) { return t.p[k].dx; }
static inline int32_t texAt(const PartTex &t, int k, int ox, int oy) {
  return t.p[k].at(ox, oy);
}
#endif

// D: the layer has a depth plane, G: interpolated (Gouraud) color, T: textured
template <bool D, bool G, bool T>
struct TriRec : TriHead,
                std::conditional_t<D, PartZ, PartNoZ>,
                std::conditional_t<G, PartSmooth, PartFlat>,
                std::conditional_t<T, PartTex, PartNoTex> {
  static constexpr bool HAS_DEPTH = D;
  static constexpr bool SMOOTH = G;
  static constexpr bool TEXTURED = T;
};

// Where the parts of a record lie behind its header, in every layout: PartZ
// right after the header, the color part after that (or right after the
// header in a layer without depth) and the texture part after the color
// part. depthAt() and spanAttrs() reach the parts through these offsets
// rather than through the record type, so that a rasterizer, which knows
// only its own flat / textured variant, evaluates a span in one path
// whatever the layer. The layout is checked below.
static constexpr size_t alignUpTo(size_t v, size_t a) {
  return (v + a - 1) & ~(a - 1);
}
static constexpr size_t colorPartOffset(bool depth) {
  return sizeof(TriHead) + (depth ? sizeof(PartZ) : 0);
}
template <bool G>
static constexpr size_t texPartOffset(bool depth) {
  return alignUpTo(
      colorPartOffset(depth) + (G ? sizeof(PartSmooth) : sizeof(PartFlat)),
      alignof(PartTex));
}
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif
#if SHAPOGFX3D_DEPTH_BITS == 16 || SHAPOGFX3D_COMPACT_Z
#define SHAPOGFX3D_Z_FIRST z0
#else
#define SHAPOGFX3D_Z_FIRST z
#endif
// The offsets of the parts a layout has (a part it lacks reports the expected
// value)
template <bool D, bool G, bool T, bool HAS = D>
struct RecZOffset {
  using R = TriRec<D, G, T>;
  static constexpr size_t v = offsetof(R, SHAPOGFX3D_Z_FIRST);
};
template <bool D, bool G, bool T>
struct RecZOffset<D, G, T, false> {
  static constexpr size_t v = sizeof(TriHead);
};
template <bool D, bool G, bool T, bool SMOOTH = G>
struct RecColorOffset {
  using R = TriRec<D, G, T>;
  static constexpr size_t v = offsetof(R, c0);
};
template <bool D, bool G, bool T>
struct RecColorOffset<D, G, T, false> {
  using R = TriRec<D, G, T>;
  static constexpr size_t v = offsetof(R, r);
};
template <bool D, bool G, bool T, bool HAS = T>
struct RecTexOffset {
  using R = TriRec<D, G, T>;
  static constexpr size_t v = offsetof(R, tex);
};
template <bool D, bool G, bool T>
struct RecTexOffset<D, G, T, false> {
  static constexpr size_t v = texPartOffset<G>(D);
};
template <bool D, bool G, bool T>
struct RecLayoutCheck {
  static_assert(RecZOffset<D, G, T>::v == sizeof(TriHead),
                "PartZ must follow the header");
  static_assert(RecColorOffset<D, G, T>::v == colorPartOffset(D),
                "the color part must follow the depth part");
  static_assert(RecTexOffset<D, G, T>::v == texPartOffset<G>(D),
                "PartTex must follow the color part");
  static constexpr bool ok = true;
};
static_assert(RecLayoutCheck<false, false, false>::ok &&
                  RecLayoutCheck<false, false, true>::ok &&
                  RecLayoutCheck<false, true, false>::ok &&
                  RecLayoutCheck<false, true, true>::ok &&
                  RecLayoutCheck<true, false, false>::ok &&
                  RecLayoutCheck<true, false, true>::ok &&
                  RecLayoutCheck<true, true, false>::ok &&
                  RecLayoutCheck<true, true, true>::ok,
              "record layout");
#undef SHAPOGFX3D_Z_FIRST
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// Records are addressed by a 16-bit offset from the start of the region in
// units of 4, 8 or 16 bytes (Graphics3D::recShift_, chosen by init() from the
// size of the region), so the triangle buffer holds up to 256 KB, 512 KB or
// 1 MB; a region of 256 KB or less keeps the 4-byte unit, where no record
// needs padding.
static constexpr size_t REC_ALIGN = alignof(TriHead) > 4 ? alignof(TriHead) : 4;
static constexpr unsigned REC_SHIFT_MIN = 2, REC_SHIFT_MAX = 4;
static constexpr size_t REC_REGION_MAX = (size_t)0xFFFFu << REC_SHIFT_MAX;
static_assert(REC_ALIGN <= ((size_t)1 << REC_SHIFT_MIN), "record alignment");

// Size of each record layout, indexed by recIndex()
static constexpr size_t TRI_REC_SIZE[8] = {
    sizeof(TriRec<false, false, false>), sizeof(TriRec<false, false, true>),
    sizeof(TriRec<false, true, false>),  sizeof(TriRec<false, true, true>),
    sizeof(TriRec<true, false, false>),  sizeof(TriRec<true, false, true>),
    sizeof(TriRec<true, true, false>),   sizeof(TriRec<true, true, true>),
};
static inline int recIndex(bool depth, bool smooth, bool tex) {
  return (depth ? 4 : 0) | (smooth ? 2 : 0) | (tex ? 1 : 0);
}

// One entry per primitive: the offset of its record from the start of the
// region, in 4 bytes. beginRender() sorts the entries of each layer by depth.
// Each render context keeps a scanline-list link per entry as well (see
// RenderContext::link), which is where the rest of an entry's bytes go.
using TriEntry = uint16_t;

struct LayerDesc {
  int32_t first;  // index of the first entry of the layer
  uint8_t id;     // LayerId byte stored in the records and spans
};

// A span on a scanline: a pixel range and the primitive covering it. Its
// attributes are evaluated from the record's planes when it is drawn (and
// its depth where two spans overlap), so cutting a span only moves its ends.
struct Span {
  coord_t x0, x1;  // pixel range [x0, x1)
  uint8_t lay;     // LayerId of the primitive (see fragNearer())
  const TriHead *tri;
  Span *next;
};

// Attributes of a primitive that are linear in screen space, as its setup
// computes them (in the record formats), and the planes it hands to
// storePrimitive(). The flat color replaces r, g, b where they are equal.
// Without texturing the texture attributes take no room (A_COUNT stops
// before them).
enum : int {
  A_Z,
  A_R,
  A_G,
  A_B,
  A_T0,
  A_T1,
  A_T2,
  A_COUNT = SHAPOGFX3D_TEXTURE ? 7 : 4
};
struct PlaneSet {
  Plane p[A_COUNT];  // A_T*: (u/w, v/w, 1/w), or (u, v) at level 0
  uint8_t fr, fg, fb;
  uint8_t log2w, log2h, log2s;  // textured primitives, see PartTex
  const Texture *tex;           // textured primitives
};

// The state of one render() call: its span pool and span lists, the
// per-scanline triangle lists and the links of the active triangle list. A
// renderer holds Config::renderContexts of them, so that as many render()
// calls may run at the same time -- one per core, each on its own band.
struct RenderContext {
  Span *pool;
  int count;     // spans used on the current scanline
  int peak;      // most spans used on a scanline (reset by beginRender())
  int dropped;   // spans dropped because the pool overflowed
  Span *opaque;  // ascending x, non-overlapping
  Span *transHead, *transTail;        // insertion order (farthest first)
  // Per HINT_COLUMNS columns of the screen: an opaque span of the current
  // scanline that ends at or before the first of those columns (or null),
  // where the search for an insertion point may start; one more at the end
  Span **hint;
  uint16_t *bucketHead, *bucketTail;  // per scanline: entries starting there
  uint16_t *link;  // per entry: the next of its list (placed by beginRender())
};

struct StackEntry {
  mat4f matrix;
  const Material *material;
};

// Direct-mapped cache of transformed vertices, reused within putPrimitive()
struct CachedVertex {
  ShadedVertex sv;
  view_t viewZ;
  // Added by finishVertex() when the first triangle around the vertex that
  // faces the viewer needs them
#if !SHAPOGFX3D_FIXED_POINT
  mutable int32_t x, y;  // sv.sx and sv.sy in 16.16
  mutable float attrZ;   // depth attribute of the setup (biased, x Z_ONE)
#endif
  uint16_t tag;  // vertex index (NONE = empty)
  bool ok;  // false: in front of the near plane (the whole triangle is dropped)
  mutable uint8_t outside;  // Outside
#if SHAPOGFX3D_DEPTH_MAP
  bool mapOk;    // map[] is valid (the vertex is in front of the map's viewer)
  float map[3];  // position in the depth map: x, y in texels, depth 0..65535
#endif
};

// Vertex of a point or line: view-space position and unlit color (0..255)
struct UnlitVertex {
  ViewPos view;
  vcolor_t r, g, b;
};

#if SHAPOGFX3D_FIXED_POINT
// A vertex as the fixed-point stage reads it, from any of the three input
// forms (vertexAtQ())
struct VertexQ {
  int32_t p[3];  // model units, 16.16
  int32_t n[3];  // Q15
  int32_t u, v;  // texture-space units, 16.16 (texels after x texture size)
  gfx2d::Color color;
};
// What the vertex stage takes in
using StageVertex = VertexQ;
#else
using StageVertex = Vertex;
#endif

// Per-primitive constants of the vertex stage
struct PrimSetup {
  const Material *mat;
  const Texture *tex;  // nullptr when untextured
  float texW, texH;
  // What the headers of its triangles have in common (setupHeaders()), the
  // first two for flat [0] and smooth [1] triangles
  uint8_t flags[2], rasterFn[2];
  uint8_t alpha64;
  bool textured;                // the records have texture coordinates
  uint8_t log2w, log2h, log2s;  // see PartTex
  bool envMap;
  bool lit;          // some light is enabled
  bool viewNormal;   // the view-space normal is needed (environment map, or a
                     // light with a non-uniformly scaled matrix)
  vec3f lightModel;  // light direction (towards the light) in model space,
                     // scaled so that dot(normal, lightModel) is the diffuse
                     // factor; valid when lit && !viewNormal
#if SHAPOGFX3D_FIXED_POINT
  int32_t lightModelQ[3];  // lightModel, Q24
  int32_t amb[3], dif[3];  // material colors, 8.8
  int32_t alpha256;        // opacity, 0..256
  int32_t texWq, texHq;    // texture size in texels (integers)
  int32_t depthBias;       // in the format of the depth attribute
  // VertexBuffer::scale as a normalized fixed-point value (scale x 2^(16 +
  // scaleSh) in [2^29, 2^30), or plain 16.16 for a scale of 2^13 and more)
  // and bias in 16.16, for decoding packed vertices in integers
  int32_t scaleQ[3], biasQ[3];
  uint8_t scaleSh[3];
  bool vertexColor, add;
#endif
#if SHAPOGFX3D_SHADER
  uint8_t shader;  // handle of the span shader (TriHead::shader)
  bool uv;         // untextured, but with texture coordinates
#endif
#if SHAPOGFX3D_SKIN
  // The buffer's weights and the joint matrices (setSkin()), or nullptr:
  // not skinned
  const SkinVertex *weights;
  int joints;
#if SHAPOGFX3D_FIXED_POINT
  const MatQ *skin;
#else
  const mat4f *skin;
#endif
#endif
};

static constexpr int STACK_DEPTH = SHAPOGFX3D_STACK_DEPTH;
static constexpr int LAYER_MAX = SHAPOGFX3D_LAYER_MAX;
static constexpr int SPAN_CAPACITY_MIN = 32;
static constexpr int SPAN_CAPACITY_MAX = 512;
static constexpr int RENDER_CONTEXTS_MAX = 4;
static constexpr int VCACHE_SIZE = SHAPOGFX3D_VCACHE_SIZE;
static constexpr int SKIN_JOINTS = SHAPOGFX3D_SKIN_JOINTS;
static constexpr uint16_t NONE = 0xFFFF;
// Columns per entry of RenderContext::hint (a power of two)
static constexpr int HINT_SHIFT = 4;
static constexpr int HINT_COLUMNS = 1 << HINT_SHIFT;
// Groups to the left that insertOpaque() tries when a group has no hint
static constexpr int HINT_REACH = 4;

static_assert(STACK_DEPTH >= 1, "SHAPOGFX3D_STACK_DEPTH must be at least 1");
static_assert(LAYER_MAX >= 1 && LAYER_MAX <= (int)LayerId::INDEX + 1,
              "SHAPOGFX3D_LAYER_MAX must be between 1 and 128");
static_assert(VCACHE_SIZE >= 1 && (VCACHE_SIZE & (VCACHE_SIZE - 1)) == 0,
              "SHAPOGFX3D_VCACHE_SIZE must be a power of two");
static_assert(SKIN_JOINTS >= 1 && SKIN_JOINTS <= 256,
              "SHAPOGFX3D_SKIN_JOINTS must be between 1 and 256");

}  // namespace detail

using namespace detail;

// ---------------------------------------------------------------------------
// Utilities

static inline uintptr_t alignUp8(uintptr_t p) {
  return (p + 7u) & ~(uintptr_t)7u;
}

// Float to int for screen coordinates (the range is limited first)
static constexpr float COORD_MAX = 1e8f;
[[maybe_unused]] static inline int floorCoord(float v) {
  // (floor() is a library call on most microcontrollers)
  v = clampf(v, -COORD_MAX, COORD_MAX);
  const int i = (int)v;
  return i - (v < (float)i ? 1 : 0);
}

// v x scale rounded to an integer, saturating at +-maxAbs (or at the largest
// float below 2^31 where maxAbs is larger; the two differ by 127 at the very
// limit only). Converts the float setup's results to the record formats.
// Branch-free: the limits go through fminf / fmaxf (vminnm / vmaxnm on the
// Cortex-M33; the setup calls this about twenty times per triangle), which
// also map a NaN to -maxAbs instead of leaving it for the conversion. Where
// those two are library calls (Xtensa), comparisons that do the same.
[[maybe_unused]] static inline int32_t fixF(float v, float scale,
                                            int32_t maxAbs) {
  constexpr float FLOAT_INT_MAX = 2147483520.0f;  // 2^31 - 2^7
  const float lim = maxAbs > 2147483520 ? FLOAT_INT_MAX : (float)maxAbs;
#ifdef __XTENSA__
  const float s = clampf(v * scale, -lim, lim);
#else
  const float s = std::fmin(std::fmax(v * scale, -lim), lim);
#endif
  return (int32_t)(s < 0.0f ? s - 0.5f : s + 0.5f);
}

static inline int32_t clampFix(int64_t v, int32_t maxAbs) {
  return v < -maxAbs ? -maxAbs : (v > maxAbs ? maxAbs : (int32_t)v);
}

// a * b for 64-bit operands that nearly always fit 32 bits (the setup's
// coordinate differences and gradients): with SHAPOGFX_ARCH_SPLIT_MUL64 the
// product is formed inline when they do, instead of by a library call
static inline int64_t mulFit(int64_t a, int64_t b) {
#if SHAPOGFX_ARCH_SPLIT_MUL64
  if (a == (int32_t)a && b == (int32_t)b)
    return arch::mul64((int32_t)a, (int32_t)b);
#endif
  return a * b;
}

// floor(log2(v)) of a positive float, from its bits (no library call)
[[maybe_unused]] static inline int floatExponent(float v) {
  uint32_t i;
  std::memcpy(&i, &v, sizeof(i));
  return (int)((i >> 23) & 0xFFu) - 127;
}
// 2^k for -126 <= k <= 127, from its bits
[[maybe_unused]] static inline float pow2f(int k) {
  k = k < -126 ? -126 : (k > 127 ? 127 : k);
  const uint32_t i = (uint32_t)(k + 127) << 23;
  float v;
  std::memcpy(&v, &i, sizeof(v));
  return v;
}

// Sort key of a primitive (TriHead::sortKey) from the average view-space z
// of its vertices: 16 bits with the ordering of z. The float build keeps the
// top half of an integer with the ordering of the float (sign, exponent and
// 7 bits of mantissa); the fixed-point build keeps a 5-bit exponent and 10
// bits of mantissa of the 16.16 value. Primitives whose keys are equal keep
// the order they were added in.
[[maybe_unused]] static inline int16_t sortKeyOf(float z) {
  int32_t i;
  std::memcpy(&i, &z, sizeof(i));
  return (int16_t)((i ^ (int32_t)(((uint32_t)(i >> 31)) >> 1)) >> 16);
}
[[maybe_unused]] static inline int16_t sortKeyOf(int32_t z) {
  const uint32_t m = z < 0 ? (uint32_t)0 - (uint32_t)z : (uint32_t)z;
  int code = (int)m;
  if (m >= 1024) {
    const int e = 22 - __builtin_clz(m);  // 1..22
    code = (e << 10) | (int)((m >> (e - 1)) & 0x3FFu);
  }
  return (int16_t)(z < 0 ? -code : code);
}

// --- Fixed-point helpers ----------------------------------------------------
// (the fixed-point vertex stage and, in both builds, the setup of lines)

// float -> fixed with `shift` fraction bits, saturating; NaN maps to 0
[[maybe_unused]] static inline int32_t fToFix(float v, int shift,
                                              int32_t maxAbs) {
#if SHAPOGFX3D_FIXED_POINT
  // From the bits of the float: this build is for cores without an FPU,
  // where the product, the three comparisons and the conversion below are
  // library calls (some 300 instructions on a Cortex-M0+ against 25). The
  // same number: the product by a power of two is exact.
  uint32_t bits;
  std::memcpy(&bits, &v, sizeof(bits));
  const bool neg = (bits >> 31) != 0;
  const int e = (int)((bits >> 23) & 0xff);
  if (e == 0) return 0;  // 0, or too small for any shift
  if (e == 0xff && (bits & 0x7fffffu) != 0) return 0;  // NaN
  // |v| = m x 2^(e - 150)
  const uint32_t m = (bits & 0x7fffffu) | 0x800000u;
  const int up = e - 150 + shift;
  uint32_t mag;
  if (up >= 8) {
    mag = (uint32_t)maxAbs;
  } else if (up >= 0) {
    mag = m << up;
  } else {
    mag = up > -24 ? m >> -up : 0;
  }
  if (mag >= (uint32_t)maxAbs) mag = (uint32_t)maxAbs;
  return neg ? -(int32_t)mag : (int32_t)mag;
#else
  const float s = v * (float)((int64_t)1 << shift);
  const float lim = (float)maxAbs;
  if (s != s) return 0;
  if (s <= -lim) return -maxAbs;
  if (s >= lim) return maxAbs;
  return (int32_t)s;
#endif
}
// Leading zeros of a nonzero 64-bit value, from 32-bit counts (one
// instruction each from the Cortex-M3 on)
static inline int clz64(uint64_t v) {
  const uint32_t hi = (uint32_t)(v >> 32);
  return hi ? __builtin_clz(hi) : 32 + __builtin_clz((uint32_t)v);
}

// A divisor as a normalized 16-bit reciprocal, so that several dividends can
// share the division: 1 / |den| ~= rcp * 2^(ds - 79). It takes one 32-bit
// division, and a quotient (mulRcp()) one 16 x 16 -> 32-bit product, for
// about 15 significant bits -- plenty for what the setup divides (1/w, edge
// slopes, plane gradients), and no 64-bit multiplication on a core without
// one.
struct Rcp {
  uint32_t rcp;  // (2^15, 2^16)
  int ds;
  bool neg, zero;
};
static inline Rcp makeRcp(int64_t den) {
  Rcp r;
  r.zero = (den == 0);
  r.neg = den < 0;
  if (r.zero) {
    r.rcp = 0;
    r.ds = 0;
    return r;
  }
  const uint64_t u = r.neg ? (uint64_t)0 - (uint64_t)den : (uint64_t)den;
  r.ds = clz64(u);
  r.rcp = 0xFFFFFFFFu / (uint32_t)((u << r.ds) >> 47);  // / [2^16, 2^17)
  return r;
}
// num / den * 2^shift, saturating at +-maxAbs
static inline int32_t mulRcp(int64_t num, const Rcp &d, int shift,
                             int32_t maxAbs) {
  if (num == 0 || d.zero) return 0;
  const bool neg = (num < 0) != d.neg;
  const uint64_t u = num < 0 ? (uint64_t)0 - (uint64_t)num : (uint64_t)num;
  const int ns = clz64(u);
  // The top 16 bits of the dividend times the reciprocal
  const uint32_t p = (uint32_t)((u << ns) >> 48) * d.rcp;
  const int e = d.ds - ns - 31 + shift;  // num / den * 2^shift = p * 2^e
  uint64_t r;
  if (e >= 32 || (e > 0 && (p >> (32 - e)) != 0)) {
    r = (uint64_t)maxAbs;
  } else if (e >= 0) {
    r = (uint64_t)p << e;
  } else {
    r = (-e >= 32) ? 0 : (p >> -e);
  }
  if (r > (uint64_t)maxAbs) r = (uint64_t)maxAbs;
  return neg ? -(int32_t)r : (int32_t)r;
}
__attribute__((noinline)) static int32_t divQ(int64_t num, int64_t den,
                                              int shift, int32_t maxAbs) {
  return mulRcp(num, makeRcp(den), shift, maxAbs);
}

#if SHAPOGFX3D_FIXED_POINT
static inline int32_t clampColorFP(int32_t v) {
  return v < 0 ? 0 : (v > COLOR_MAX ? COLOR_MAX : v);
}

using gfx::intmath::isqrt32;
// A vector of any length (components up to 2^30) to a Q15 unit vector
static inline void normalizeQ15(int64_t x, int64_t y, int64_t z,
                                int32_t out[3]) {
  const uint64_t len2 = (uint64_t)(x * x + y * y + z * z);
  if (len2 == 0) {
    out[0] = out[1] = 0;
    out[2] = 1 << NORMAL_SHIFT;
    return;
  }
  int sh = 0;
  while ((len2 >> sh) >= ((uint64_t)1 << 32)) sh += 2;
  const int64_t len = (int64_t)isqrt32((uint32_t)(len2 >> sh)) << (sh / 2);
  const Rcp r = makeRcp(len);
  out[0] = mulRcp(x, r, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
  out[1] = mulRcp(y, r, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
  out[2] = mulRcp(z, r, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
}
#endif  // SHAPOGFX3D_FIXED_POINT

// Texture format usable by the rasterizer; NONE for disabled formats
static inline TexFmt texFmtOf(const Texture *tex) {
#if !SHAPOGFX3D_TEXTURE
  (void)tex;
  return TexFmt::NONE;
#else
  if (!tex || !tex->pixels) return TexFmt::NONE;
  switch (tex->format) {
#if SHAPOGFX_FORMAT_GRAY1
    case PixelFormat::GRAY1: return TexFmt::GRAY1;
#endif
#if SHAPOGFX_FORMAT_RGB444
    case PixelFormat::RGB444: return TexFmt::RGB444;
#endif
#if SHAPOGFX_FORMAT_ARGB4444
    case PixelFormat::ARGB4444: return TexFmt::ARGB4444;
#endif
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case PixelFormat::RGB565_SWAPPED: return TexFmt::RGB565_SWAPPED;
#endif
#if SHAPOGFX_FORMAT_RGB565
    case PixelFormat::RGB565: return TexFmt::RGB565;
#endif
    default: return TexFmt::NONE;
  }
#endif
}

// True for a texture format with per-texel alpha (none, without texturing)
// The texture format whose texels are a target format's pixels, if any
static constexpr TexFmt texFmtOf(PixelFormat f) {
#if SHAPOGFX3D_TEXTURE
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
  if (f == PixelFormat::RGB565_SWAPPED) return TexFmt::RGB565_SWAPPED;
#endif
#if SHAPOGFX_FORMAT_RGB565
  if (f == PixelFormat::RGB565) return TexFmt::RGB565;
#endif
#endif
  (void)f;
  return TexFmt::NONE;
}

static constexpr bool texFmtHasAlpha(TexFmt f) {
#if SHAPOGFX3D_TEXTURE
  return f == TexFmt::ARGB4444;
#else
  (void)f;
  return false;
#endif
}

// The texture actually used by a material (nullptr if unused or unsupported)
static inline const Texture *materialTexture(const Material *mat) {
#if !SHAPOGFX3D_TEXTURE
  (void)mat;
  return nullptr;
#else
  const Texture *tex =
      (mat->flags & (MaterialFlags::TEXTURE | MaterialFlags::ENV_MAP))
          ? mat->texture
          : nullptr;
  return texFmtOf(tex) != TexFmt::NONE ? tex : nullptr;
#endif
}

// ---------------------------------------------------------------------------
// Initialization

void Graphics3D::init(const Config &cfg) {
  *this = Graphics3D();
  const int16_t w = cfg.screenWidth, h = cfg.screenHeight;
  screenW_ = w;
  screenH_ = h;
  arenaSize_ = cfg.arenaSize;
  if (w <= 0 || h <= 0 || w > SHAPOGFX_COORD_MAX || h > SHAPOGFX_COORD_MAX ||
      !cfg.arena) {
    *this = Graphics3D();
    return;
  }

  uintptr_t p = (uintptr_t)cfg.arena;
  const uintptr_t end = p + cfg.arenaSize;
  p = alignUp8(p);
  auto avail = [&]() -> size_t { return (end > p) ? (size_t)(end - p) : 0; };

  // Render contexts, each with its line buckets (screenH x 2)
  const int nctx =
      std::max(1, std::min(RENDER_CONTEXTS_MAX, (int)cfg.renderContexts));
  const size_t ctxBytes = alignUp8((size_t)nctx * sizeof(RenderContext));
  const size_t bucketBytes = alignUp8((size_t)h * 2 * sizeof(uint16_t));
  // (one more than the groups: that of a span that ends at the right edge)
  const size_t hintBytes = alignUp8(
      (size_t)(((w + HINT_COLUMNS - 1) >> HINT_SHIFT) + 1) * sizeof(Span *));
  // Fixed allocations: layer table, matrix stack, vertex cache
  const size_t layerBytes = alignUp8((size_t)LAYER_MAX * sizeof(LayerDesc));
  const size_t stackBytes = alignUp8((size_t)STACK_DEPTH * sizeof(StackEntry));
  const size_t vcacheBytes =
      alignUp8((size_t)VCACHE_SIZE * sizeof(CachedVertex));
  // The fixed-point copy of the joint matrices (setSkin())
  const size_t skinBytes = (SHAPOGFX3D_SKIN && SHAPOGFX3D_FIXED_POINT)
                               ? alignUp8((size_t)SKIN_JOINTS * sizeof(MatQ))
                               : 0;
  if (avail() <
      ctxBytes + nctx * (bucketBytes + hintBytes) + layerBytes + stackBytes +
          vcacheBytes + skinBytes) {
    *this = Graphics3D();
    return;
  }
  contexts_ = (RenderContext *)p;
  contextCount_ = nctx;
  linkedCount_ = -1;
  p += ctxBytes;
  for (int c = 0; c < nctx; c++) {
    RenderContext &rc = contexts_[c];
    rc = RenderContext();
    rc.bucketHead = (uint16_t *)p;
    rc.bucketTail = rc.bucketHead + h;
    p += bucketBytes;
    rc.hint = (Span **)p;
    p += hintBytes;
  }
  layers_ = (LayerDesc *)p;
  p += layerBytes;
  stack_ = (StackEntry *)p;
  p += stackBytes;
  vcache_ = (CachedVertex *)p;
  p += vcacheBytes;
  skinQ_ = skinBytes ? (MatQ *)p : nullptr;
  p += skinBytes;
  arenaFixed_ = (size_t)(p - (uintptr_t)cfg.arena);

  // Span pools, one per context: as requested, or a quarter of the
  // remaining space shared among the contexts
  int spanCap = cfg.spanCapacity;
  if (spanCap <= 0) {
    spanCap = (int)((avail() / 4) / (sizeof(Span) * nctx));
    spanCap = std::max(SPAN_CAPACITY_MIN, std::min(SPAN_CAPACITY_MAX, spanCap));
  }
  spanCap = std::min(spanCap, (int)(avail() / (sizeof(Span) * nctx)));
  spanCapacity_ = spanCap;
  for (int c = 0; c < nctx; c++) {
    contexts_[c].pool = (Span *)p;
    p += (size_t)spanCap * sizeof(Span);
  }
  p = alignUp8(p);

  // Triangle buffer: everything that remains, entries growing up from its
  // start and records down from its end
  size_t region = avail();
  if (region > REC_REGION_MAX) region = REC_REGION_MAX;
  // The smallest unit whose 16-bit offset reaches the whole region
  unsigned shift = REC_SHIFT_MIN;
  while (region > ((size_t)0xFFFFu << shift)) shift++;
  recShift_ = (uint8_t)shift;
  region &= ~((size_t)(1u << shift) - 1);
  recBase_ = (uint8_t *)p;
  entries_ = (TriEntry *)p;
  entryBytes_ = (int)sizeof(TriEntry) + nctx * (int)sizeof(uint16_t) +
                2 * (int)sizeof(int16_t);
  recEnd_ = recBase_ + region;
  recTop_ = recEnd_;
  if (spanCap <= 0 || region < (size_t)entryBytes_ + TRI_REC_SIZE[7]) {
    *this = Graphics3D();
    return;
  }
}

void Graphics3D::deinit() { *this = Graphics3D(); }

// ---------------------------------------------------------------------------
// Scene construction

void Graphics3D::beginScene() {
  triCount_ = 0;
  linkedCount_ = -1;
  triDropped_ = 0;
  badIndices_ = 0;
  nodesDropped_ = 0;
  stackTop_ = 0;
  recTop_ = recEnd_;
  layerCount_ = 0;
  layersDropped_ = 0;
  shaderCount_ = 0;
  shadersDropped_ = 0;
  depthMap_ = nullptr;
  depthMapOpen_ = false;
  depthMapTris_ = 0;
  layerFlags_ = 0;
  layerOpen_ = false;
  cur_ = mat4f::identity();
  curQDirty_ = true;
  skin_ = nullptr;
  skinCount_ = 0;
}

void Graphics3D::endScene() {
  layerOpen_ = false;
  depthMapOpen_ = false;
}

void Graphics3D::beginLayer(uint32_t flags) {
  if (layerCount_ >= LAYER_MAX) {
    layersDropped_++;  // no free layer: what follows stays in the current one
    return;
  }
  layerOpen_ = false;  // opened by the next primitive
  layerFlags_ = flags;
}

void Graphics3D::endLayer() {
  layerOpen_ = false;
  layerFlags_ = 0;
}

// Layer byte of the primitive being emitted; opens a layer when none is
uint8_t Graphics3D::layerByte() {
  if (!layerOpen_) {
    if (layerCount_ < LAYER_MAX) {
      LayerDesc &l = layers_[layerCount_];
      l.first = triCount_;
      l.id = (uint8_t)(layerCount_ |
                       ((layerFlags_ & LayerFlags::NO_DEPTH) ? LayerId::NO_DEPTH
                                                             : 0));
      layerCount_++;
    }
    layerOpen_ = true;
  }
  return layers_[layerCount_ - 1].id;
}

// Reserve a record and register its entry. Records are packed downwards from
// the end of the region and the entries upwards from its start, so the buffer
// is full when the two meet. The space between them keeps room for the links
// of every render context and the row ranges, which beginRender() places there.
uint8_t *Graphics3D::allocRecord(size_t size) {
  if (!recBase_ || triCount_ >= (int)NONE) return nullptr;
  const size_t unit = (size_t)1 << recShift_;
  size = (size + unit - 1) & ~(unit - 1);
  uint8_t *rec = recTop_ - size;
  if (rec < recBase_ + (size_t)(triCount_ + 1) * (size_t)entryBytes_) {
    return nullptr;
  }
  recTop_ = rec;
  entries_[triCount_] = (TriEntry)((size_t)(rec - recBase_) >> recShift_);
  return rec;
}

void Graphics3D::loadIdentity() {
  cur_ = mat4f::identity();
  curQDirty_ = true;
}

// The products of the matrix calls, with what a general 4 x 4 product would
// multiply by 0 or 1 left out: the same numbers for a fraction of the float
// operations, which are library calls on a core without an FPU.

// a * b for a `b` without perspective (rows 0, 0, 0, 1)
static mat4f mulAffine(const mat4f &a, const mat4f &b) {
  mat4f r;
  for (int col = 0; col < 4; col++) {
    const float x = b.m[col * 4], y = b.m[col * 4 + 1], z = b.m[col * 4 + 2];
    for (int row = 0; row < 4; row++) {
      float sum = a.m[row] * x;
      sum += a.m[4 + row] * y;
      sum += a.m[8 + row] * z;
      if (col == 3) sum += a.m[12 + row];
      r.m[col * 4 + row] = sum;
    }
  }
  return r;
}

void Graphics3D::translate(const vec3f &v) { translate(v.x, v.y, v.z); }
void Graphics3D::translate(float x, float y, float z) {
  for (int row = 0; row < 4; row++) {
    float sum = cur_.m[row] * x;
    sum += cur_.m[4 + row] * y;
    sum += cur_.m[8 + row] * z;
    cur_.m[12 + row] = sum + cur_.m[12 + row];
  }
  curQDirty_ = true;
}
void Graphics3D::rotate(float angle, const vec3f &axis) {
  cur_ = mulAffine(cur_, mat4f::rotation(angle, axis));
  curQDirty_ = true;
}
void Graphics3D::rotate(float angle, float x, float y, float z) {
  rotate(angle, vec3f{x, y, z});
}
void Graphics3D::scale(const vec3f &v) { scale(v.x, v.y, v.z); }
void Graphics3D::scale(float x, float y, float z) {
  for (int row = 0; row < 4; row++) {
    cur_.m[row] *= x, cur_.m[4 + row] *= y, cur_.m[8 + row] *= z;
  }
  curQDirty_ = true;
}
void Graphics3D::transform(const mat4f &m) {
  const bool affine =
      m.m[3] == 0.0f && m.m[7] == 0.0f && m.m[11] == 0.0f && m.m[15] == 1.0f;
  cur_ = affine ? mulAffine(cur_, m) : cur_ * m;
  curQDirty_ = true;
}
void Graphics3D::lookAt(const vec3f &eye, const vec3f &target,
                        const vec3f &up) {
  cur_ = mulAffine(cur_, mat4f::lookAt(eye, target, up));
  curQDirty_ = true;
  if (stackTop_ == 0) setEnvironmentMapAxes();
}

bool Graphics3D::pushState() {
  if (!stack_ || stackTop_ >= STACK_DEPTH) return false;
  stack_[stackTop_].matrix = cur_;
  stack_[stackTop_].material = curMat_;
  stackTop_++;
  return true;
}

void Graphics3D::popState() {
  if (!stack_ || stackTop_ <= 0) return;
  stackTop_--;
  cur_ = stack_[stackTop_].matrix;
  curQDirty_ = true;
  curMat_ = stack_[stackTop_].material;
}

void Graphics3D::setMaterial(const Material &mat) { curMat_ = &mat; }

void Graphics3D::setSkin(const mat4f *joints, int count) {
  if (!joints || count <= 0) {
    skin_ = nullptr;
    skinCount_ = 0;
    return;
  }
  skin_ = joints;
  skinCount_ = count < SKIN_JOINTS ? count : SKIN_JOINTS;
  skinQReady_ = false;
}

void Graphics3D::enableParallelLight(const vec3f &dir, const colorf &col) {
  lightEnabled_ = true;
  lightDir_ = normalize(cur_.transformDir(dir));
  lightCol_ = col;
  lightModelDirty_ = true;
#if SHAPOGFX3D_FIXED_POINT
  lightQ_.dir[0] = fToFix(lightDir_.x, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
  lightQ_.dir[1] = fToFix(lightDir_.y, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
  lightQ_.dir[2] = fToFix(lightDir_.z, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
  lightQ_.col[0] = fToFix(col.r, COLOR_SHIFT, 1 << 15);
  lightQ_.col[1] = fToFix(col.g, COLOR_SHIFT, 1 << 15);
  lightQ_.col[2] = fToFix(col.b, COLOR_SHIFT, 1 << 15);
#endif
}

void Graphics3D::setEnvironmentMapAxes() {
  for (int k = 0; k < 3; k++) {
    const float *c = &cur_.m[k * 4];
    envAxes_[k] = normalize(vec3f{c[0], c[1], c[2]});
#if SHAPOGFX3D_FIXED_POINT
    envAxesQ_[k][0] = fToFix(envAxes_[k].x, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
    envAxesQ_[k][1] = fToFix(envAxes_[k].y, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
    envAxesQ_[k][2] = fToFix(envAxes_[k].z, NORMAL_SHIFT, 1 << NORMAL_SHIFT);
#endif
  }
}

void Graphics3D::disableParallelLight() { lightEnabled_ = false; }

void Graphics3D::enableEnvironmentLight(const colorf &col) {
  envEnabled_ = true;
  envCol_ = col;
#if SHAPOGFX3D_FIXED_POINT
  lightQ_.env[0] = fToFix(col.r, COLOR_SHIFT, 1 << 15);
  lightQ_.env[1] = fToFix(col.g, COLOR_SHIFT, 1 << 15);
  lightQ_.env[2] = fToFix(col.b, COLOR_SHIFT, 1 << 15);
#endif
}

void Graphics3D::disableEnvironmentLight() { envEnabled_ = false; }

void Graphics3D::setClearColor(const colorf &col) {
  clearColor_ = col;
  clearColor8_ = gfx2d::makeColorF(col);
  clearEnabled_ = true;
}

void Graphics3D::disableClear() { clearEnabled_ = false; }

void Graphics3D::setPerspectiveProjection(float fovY, float aspect, float zNear,
                                          float zFar) {
  proj_ = mat4f::perspective(fovY, aspect, zNear, zFar);
  projKind_ = ProjKind::PERSPECTIVE;
  zNear_ = zNear;
  projQDirty_ = true;
}

void Graphics3D::setOrthographicProjection(float left, float right,
                                           float bottom, float top, float zNear,
                                           float zFar) {
  proj_ = mat4f::orthographic(left, right, bottom, top, zNear, zFar);
  projKind_ = ProjKind::ORTHOGRAPHIC;
  zNear_ = zNear;
  projQDirty_ = true;
}

// ---------------------------------------------------------------------------
// Fog, depth output and depth maps

void Graphics3D::enableFog(const colorf &color, float start, float end) {
  fogMode_ = FogMode::LINEAR;
  fogColor_ = color;
  fogStart_ = start;
  fogEnd_ = end > start ? end : start;
}

void Graphics3D::enableFogExp(const colorf &color, float density,
                              bool squared) {
  fogMode_ = squared ? FogMode::EXP2 : FogMode::EXP;
  fogColor_ = color;
  fogDensity_ = density > 0.0f ? density : 0.0f;
}

namespace detail {

// The NDC depth of a record in 8.24 to the distance along the view axis
// (w = -z of view space) times `scale`, for the projection p (see DepthQ).
// Perspective: z = -m10 + m14 / w, so with a = -m10 and b = -m14 (both in
// 8.24), a - z = b / w and w scale = b scale / (a - z). Orthographic: z =
// -m10 w + m14, so w scale = (z - m14) scale / -m10.
static DepthQ makeDepthQ(const mat4f &p, float scale) {
  DepthQ q = {};
  const float *m = p.m;
  if (!(scale > 0.0f) || m[3] != 0.0f || m[7] != 0.0f) return q;
  if (m[11] == -1.0f && m[15] == 0.0f) {
    const float a = -m[10] * Z_ONE_F, b = -m[14] * Z_ONE_F;
    if (!(b > 0.0f) || !(std::fabs(a) < 1073741824.0f)) return q;
    // c = b scale / 2^shift below 2^30; (a - z) is shifted alike
    float c = b * scale;
    int shift = 0;
    while (c >= 1073741824.0f && shift < 24) {
      c *= 0.5f;
      shift++;
    }
    if (c >= 1073741824.0f || c < 1.0f) return q;
    q.kind = 1;
    q.shift = (int8_t)shift;
    q.a = (int32_t)a;
    q.c = (int32_t)c;
  } else if (m[11] == 0.0f && m[15] == 1.0f && m[10] != 0.0f) {
    const float a = m[14] * Z_ONE_F;
    // (z - a) c >> 32 with c = scale 2^32 / (-m10 2^24)
    const float c = scale * 256.0f / -m[10];
    if (!(std::fabs(c) < 2147483520.0f) || !(std::fabs(a) < 1073741824.0f))
      return q;
    q.kind = 2;
    q.a = (int32_t)a;
    q.c = (int32_t)c;
  }
  return q;
}

// DepthQ at the NDC depth z (8.24): 0 .. max (max beyond, and for kind 0)
static inline uint32_t depthQEval(const DepthQ &q, int32_t z, uint32_t max) {
  if (q.kind == 1) {
    const int32_t t = (int32_t)(((int64_t)q.a - z) >> q.shift);
    if (t <= 0) return max;
    const uint32_t v = (uint32_t)q.c / (uint32_t)t;
    return v < max ? v : max;
  }
  if (q.kind == 2) {
    const int64_t v = ((int64_t)z - q.a) * q.c >> 32;
    return v <= 0 ? 0u : (v < (int64_t)max ? (uint32_t)v : max);
  }
  return max;
}

// Fog factor 0..4096 at the NDC depth z (8.24)
static inline int32_t fogAt(const FogQ &f, int32_t z) {
  const uint32_t u = depthQEval(f.depth, z, 4096);
  const uint32_t i = u >> 6, fr = u & 63u;
  if (i >= 64) return f.lut[64];
  return f.lut[i] + (((int32_t)f.lut[i + 1] - (int32_t)f.lut[i]) * (int32_t)fr >> 6);
}

}  // namespace detail

#if SHAPOGFX3D_DEPTH_MAP
static void buildDepthMapTiles(DepthMap &map, const int16_t *box);
#endif

void Graphics3D::deriveDepthConstants() {
  fogOn_ = false;
#if SHAPOGFX3D_FOG
  if (fogMode_ != FogMode::NONE) {
    // u = d / range in Q12, where the fog is complete (or 1/4096 short of it)
    float range = fogEnd_;
    if (fogMode_ == FogMode::EXP) range = 8.3178f / fogDensity_;  // ln 4096
    if (fogMode_ == FogMode::EXP2) range = 2.8841f / fogDensity_;
    if (range > 1e-6f && range < 1e30f) {
      fogQ_.depth = makeDepthQ(proj_, 4096.0f / range);
      for (int i = 0; i <= 64; i++) {
        const float d = range * (float)i / 64.0f;
        float f;
        switch (fogMode_) {
          case FogMode::LINEAR:
            f = fogEnd_ > fogStart_ ? (d - fogStart_) / (fogEnd_ - fogStart_)
                                    : (d >= fogStart_ ? 1.0f : 0.0f);
            break;
          case FogMode::EXP: f = 1.0f - std::exp(-fogDensity_ * d); break;
          default: {
            const float k = fogDensity_ * d;
            f = 1.0f - std::exp(-k * k);
            break;
          }
        }
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        fogQ_.lut[i] = (uint16_t)(f * 4096.0f + 0.5f);
      }
      if (fogMode_ != FogMode::LINEAR) fogQ_.lut[64] = 4096;
      fogQ_.color = gfx2d::makeColor(
          (uint8_t)(clamp01(fogColor_.r) * 255.0f + 0.5f),
          (uint8_t)(clamp01(fogColor_.g) * 255.0f + 0.5f),
          (uint8_t)(clamp01(fogColor_.b) * 255.0f + 0.5f));
      fogOn_ = fogQ_.depth.kind != 0;
    }
  }
#endif
#if SHAPOGFX3D_DEPTH_MAP
  if (depthMap_) {
    // Screen (x, y in pixels, NDC z, 1) to NDC, to view space by the
    // inverse projection, to the map (depthMapView_ includes its viewport)
    mat4f fromScreen = mat4f::identity();
    fromScreen.m[0] = 2.0f / (float)screenW_;
    fromScreen.m[12] = -1.0f;
    fromScreen.m[5] = -2.0f / (float)screenH_;
    fromScreen.m[13] = 1.0f;
    const mat4f s = depthMapView_ * (proj_.inverse() * fromScreen);
    for (int i = 0; i < 16; i++) depthMap_->screenToMap[i] = s.m[i];
    buildDepthMapTiles(*depthMap_, depthMapBox_);
  }
#endif
}

#if SHAPOGFX3D_DEPTH_MAP
// The nearest and the farthest depth of each tile, pairs row by row, from
// the texels in `box` (columns [0], [2), rows [1], [3)): the others hold
// 0xFFFF since beginDepthMap()
static void buildDepthMapTiles(DepthMap &map, const int16_t *box) {
  if (!map.tiles) return;
  constexpr int T = DepthMap::TILE;
  const int cols = map.tileColumns(), rows = map.tileRows();
  const int tx0 = box[0] / T, tx1 = box[2] > box[0] ? (box[2] + T - 1) / T : tx0;
  const int ty0 = box[1] / T, ty1 = box[3] > box[1] ? (box[3] + T - 1) / T : ty0;
  for (int i = 0; i < cols * rows * 2; i++) map.tiles[i] = 0xFFFF;
  for (int ty = ty0; ty < ty1; ty++) {
    uint16_t *out = map.tiles + (size_t)ty * cols * 2;
    for (int tx = tx0; tx < tx1; tx++) out[tx * 2] = 0xFFFF, out[tx * 2 + 1] = 0;
    const int y1 = std::min((int)map.height, (ty + 1) * T);
    for (int y = ty * T; y < y1; y++) {
      const uint16_t *row = map.pixels + (size_t)y * map.width;
      for (int tx = tx0; tx < tx1; tx++) {
        const int x1 = std::min((int)map.width, (tx + 1) * T);
        uint16_t lo = out[tx * 2], hi = out[tx * 2 + 1];
        for (int x = tx * T; x < x1; x++) {
          const uint16_t d = row[x];
          lo = d < lo ? d : lo;
          hi = d > hi ? d : hi;
        }
        out[tx * 2] = lo, out[tx * 2 + 1] = hi;
      }
    }
  }
}
#endif

void Graphics3D::beginDepthMap(DepthMap &map) {
  depthMap_ = nullptr;
  depthMapOpen_ = false;
  depthMapFlags_ = DepthMapFlags::DEFAULT;
#if SHAPOGFX3D_DEPTH_MAP
  if (!map.pixels || map.width <= 0 || map.height <= 0) return;
  std::memset(map.pixels, 0xFF,
              (size_t)map.width * (size_t)map.height * sizeof(uint16_t));
  // The map's viewport: x' = W (x + w) / 2, y' = H (w - y) / 2, z' = 65535
  // (z + w) / 2, in homogeneous coordinates
  mat4f vp = {};
  vp.m[0] = vp.m[12] = 0.5f * (float)map.width;
  vp.m[5] = -0.5f * (float)map.height;
  vp.m[13] = 0.5f * (float)map.height;
  vp.m[10] = vp.m[14] = 32767.5f;
  vp.m[15] = 1.0f;
  depthMapView_ = vp * (map.matrix * cur_.inverse());
  depthMapBox_[0] = map.width, depthMapBox_[1] = map.height;
  depthMapBox_[2] = depthMapBox_[3] = 0;
  depthMap_ = &map;
  depthMapOpen_ = true;
#else
  (void)map;
#endif
}

#if SHAPOGFX3D_DEPTH_MAP
bool Graphics3D::depthMapVertex(float x, float y, float z,
                                float out[3]) const {
  const float *m = depthMapView_.m;
  const float w = m[3] * x + m[7] * y + m[11] * z + m[15];
  if (!(w > 1e-6f)) return false;
  const float k = 1.0f / w;
  out[0] = (m[0] * x + m[4] * y + m[8] * z + m[12]) * k;
  out[1] = (m[1] * x + m[5] * y + m[9] * z + m[13]) * k;
  const float d = (m[2] * x + m[6] * y + m[10] * z + m[14]) * k;
  out[2] = d < 0.0f ? 0.0f : (d > 65535.0f ? 65535.0f : d);
  // far beyond the map: no use (and no overflow in the rasterizer)
  return std::fabs(out[0]) < 1e6f && std::fabs(out[1]) < 1e6f;
}

// Draw a triangle into the depth map: the pixels whose centers it covers
// take its depth where it is nearer than what they hold. False when it is
// culled or covers none.
static bool drawDepthTriangle(DepthMap &map, const float *p0, const float *p1,
                              const float *p2, uint32_t flags) {
  const float area2 =
      (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (p1[1] - p0[1]);
  if (area2 == 0.0f || area2 != area2) return false;
  // (y down, as on the screen: front-facing = negative area)
  if ((flags & DepthMapFlags::CULL_FRONT) && area2 < 0.0f) return false;
  if ((flags & DepthMapFlags::CULL_BACK) && area2 > 0.0f) return false;
  const float *v0 = p0, *v1 = p1, *v2 = p2;
  if (v1[1] < v0[1]) std::swap(v0, v1);
  if (v2[1] < v1[1]) std::swap(v1, v2);
  if (v1[1] < v0[1]) std::swap(v0, v1);
  const int W = map.width, H = map.height;
  const int r0 = std::max(0, (int)std::ceil(v0[1] - 0.5f));
  const int r1 = std::min(H, (int)std::ceil(v2[1] - 0.5f));
  if (r0 >= r1) return false;
  // The depth plane, in 16.8
  const float inv = 1.0f / area2;
  const float dzdx = ((p1[2] - p0[2]) * (p2[1] - p0[1]) -
                      (p2[2] - p0[2]) * (p1[1] - p0[1])) * inv;
  const float dzdy = ((p2[2] - p0[2]) * (p1[0] - p0[0]) -
                      (p1[2] - p0[2]) * (p2[0] - p0[0])) * inv;
  const int32_t zdx = (int32_t)(dzdx * 256.0f);
  auto slope = [](const float *a, const float *b) {
    const float dy = b[1] - a[1];
    return dy > 0.0f ? (b[0] - a[0]) / dy : 0.0f;
  };
  const float sLong = slope(v0, v2), sTop = slope(v0, v1),
              sBot = slope(v1, v2);
  for (int r = r0; r < r1; r++) {
    const float yc = (float)r + 0.5f;
    const float xl = v0[0] + (yc - v0[1]) * sLong;
    const float xs = yc < v1[1] ? v0[0] + (yc - v0[1]) * sTop
                                : v1[0] + (yc - v1[1]) * sBot;
    const float left = std::min(xl, xs), right = std::max(xl, xs);
    const int c0 = std::max(0, (int)std::ceil(left - 0.5f));
    const int c1 = std::min(W, (int)std::ceil(right - 0.5f));
    if (c0 >= c1) continue;
    const float z0 = p0[2] + ((float)c0 + 0.5f - p0[0]) * dzdx +
                     (yc - p0[1]) * dzdy;
    int32_t z = (int32_t)(z0 * 256.0f);
    uint16_t *row = map.pixels + (size_t)r * (size_t)W;
    for (int c = c0; c < c1; c++) {
      const uint32_t d = (uint32_t)(z >> 8);
      if (d < row[c]) row[c] = (uint16_t)d;
      z += zdx;
    }
  }
  return true;
}

void Graphics3D::putDepthMapTriangle(const CachedVertex &a,
                                     const CachedVertex &b,
                                     const CachedVertex &c,
                                     const PrimSetup &ps) {
  if (!a.mapOk || !b.mapOk || !c.mapOk) return;
  if (ps.mat->blendMode == BlendMode::ADD &&
      !(depthMapFlags_ & DepthMapFlags::INCLUDE_ADD))
    return;
  if (drawDepthTriangle(*depthMap_, a.map, b.map, c.map, depthMapFlags_)) {
    // (the box of its corners, for the tiles of the map)
    const DepthMap &m = *depthMap_;
    const float x0 = std::min(a.map[0], std::min(b.map[0], c.map[0]));
    const float x1 = std::max(a.map[0], std::max(b.map[0], c.map[0]));
    const float y0 = std::min(a.map[1], std::min(b.map[1], c.map[1]));
    const float y1 = std::max(a.map[1], std::max(b.map[1], c.map[1]));
    auto fit = [](float v, int hi) {
      return v < 0.0f ? 0 : (v > (float)hi ? hi : (int)v);
    };
    int16_t *box = depthMapBox_;
    box[0] = (int16_t)std::min((int)box[0], fit(x0, m.width));
    box[1] = (int16_t)std::min((int)box[1], fit(y0, m.height));
    box[2] = (int16_t)std::max((int)box[2], fit(x1 + 1.0f, m.width));
    box[3] = (int16_t)std::max((int)box[3], fit(y1 + 1.0f, m.height));
  }
  depthMapTris_++;
}
#endif

// ---------------------------------------------------------------------------
// Vertex processing (transform + lighting + projection)

// --- The vertex stage's numbers: what the two builds do differently ---------

#if SHAPOGFX3D_FIXED_POINT
static inline int16_t sortKeyOf(view_t z) { return sortKeyOf(z.raw); }
static inline view_t nearViewOf(const ProjQ &p, float) {
  return view_t::fromRaw(-p.zNear);
}
// Halfway between two depths
static inline view_t midView(view_t a, view_t b) { return (a >> 1) + (b >> 1); }
// A channel of a vertex color to 0..255
static inline uint8_t color8(vcolor_t c) { return (uint8_t)((c.raw + 128) >> 8); }
// The depth of a record (8.24), the bias (depthBiasOf()) added
using depth_bias_t = int32_t;
static inline depth_bias_t depthBiasOf(float bias) {
  return fToFix(bias, Z_SHIFT, 1 << 30);
}
static inline int32_t recordDepth(depth_t z, depth_bias_t bias) {
  return clampFix((int64_t)z.raw + bias, Z_MAX_FP);
}
// The first pixel of a square of `size` pixels centered on s:
// floor(s - size / 2 + 0.5)
static inline int pointOrigin(screen_t s, int size) {
  return (s.raw - ((int32_t)size << (FP_SHIFT - 1)) + FP_HALF) >> FP_SHIFT;
}
// Where the segment a -> b crosses z, 0..1 from a
static inline fraction_t clipFraction(view_t z, view_t a, view_t b) {
  return fraction_t::fromRaw(divQ((int64_t)z.raw - a.raw,
                                  (int64_t)b.raw - a.raw, FP_SHIFT,
                                  1 << FP_SHIFT));
}
template <int S>
static inline fx<S> lerpTo(fx<S> p, fx<S> q, fraction_t t) {
  return fx<S>::fromRaw(
      (int32_t)(p.raw + ((((int64_t)q.raw - p.raw) * t.raw) >> FP_SHIFT)));
}
static inline ViewPos lerpTo(const ViewPos &p, const ViewPos &q, fraction_t t) {
  return {lerpTo(p.x, q.x, t), lerpTo(p.y, q.y, t), lerpTo(p.z, q.z, t)};
}
[[maybe_unused]] static inline texel_t toTexel(float texels) {
  return texel_t::fromRaw(fToFix(texels, FP_SHIFT, TEX_MAX_FP));
}
#else
static inline view_t nearViewOf(const ProjQ &, float zNear) { return -zNear; }
static inline view_t midView(view_t a, view_t b) { return (a + b) * 0.5f; }
static inline uint8_t color8(vcolor_t c) { return (uint8_t)(int)(c + 0.5f); }
using depth_bias_t = float;
static inline depth_bias_t depthBiasOf(float bias) { return bias; }
static inline int32_t recordDepth(depth_t z, depth_bias_t bias) {
  return fixF(z + bias, Z_ONE, Z_MAX_FP);
}
static inline int pointOrigin(screen_t s, int size) {
  return floorCoord(s - size * 0.5f + 0.5f);
}
static inline fraction_t clipFraction(view_t z, view_t a, view_t b) {
  return (z - a) / (b - a);
}
static inline float lerpTo(float p, float q, fraction_t t) {
  return p + (q - p) * t;
}
static inline ViewPos lerpTo(const ViewPos &p, const ViewPos &q, fraction_t t) {
  return lerp(p, q, t);
}
[[maybe_unused]] static inline texel_t toTexel(float texels) { return texels; }
#endif

#if SHAPOGFX3D_FIXED_POINT

// Bring the fixed-point copies of the current matrix and the projection up
// to date. The matrix changes with every transform call, the projection with
// the setters; both are converted once, not per vertex.
void Graphics3D::refreshFixed() {
  if (curQDirty_) {
    for (int c = 0; c < 3; c++) {
      for (int r = 0; r < 3; r++) {
        curQ_.r[c * 3 + r] = fToFix(cur_.m[c * 4 + r], MAT_SHIFT, INT32_MAX);
      }
    }
    for (int r = 0; r < 3; r++) {
      curQ_.t[r] = fToFix(cur_.m[12 + r], FP_SHIFT, INT32_MAX);
    }
    curQDirty_ = false;
    lightModelDirty_ = true;
  }
  if (projQDirty_) {
    ProjQ &p = projQ_;
    const float hw = screenW_ * 0.5f, hh = screenH_ * 0.5f;
    p.kind = (uint8_t)projKind_;
    p.zNear = fToFix(zNear_, FP_SHIFT, INT32_MAX);
    p.cx = (int32_t)screenW_ << (FP_SHIFT - 1);
    p.cy = (int32_t)screenH_ << (FP_SHIFT - 1);
    // Perspective: sx = cx + (x / w) * m[0] * (W / 2); z = -m[10] + m[14] / w
    // (with w = -z of view space, as the float stage computes it)
    p.fx = fToFix(proj_.m[0] * hw, 8, INT32_MAX);
    p.fy = fToFix(proj_.m[5] * hh, 8, INT32_MAX);
    p.zA = fToFix(-proj_.m[10], 24, INT32_MAX);
    p.zB = fToFix(proj_.m[14], FP_SHIFT, INT32_MAX);
    // Orthographic: sx = x * m[0] * (W / 2) + (m[12] / 2 + 1 / 2) * W
    p.sxScale = fToFix(proj_.m[0] * hw, 16, INT32_MAX);
    p.syScale = fToFix(-proj_.m[5] * hh, 16, INT32_MAX);
    p.sxOff =
        fToFix((proj_.m[12] * 0.5f + 0.5f) * screenW_, FP_SHIFT, INT32_MAX);
    p.syOff =
        fToFix((0.5f - proj_.m[13] * 0.5f) * screenH_, FP_SHIFT, INT32_MAX);
    p.zScale = fToFix(proj_.m[10], 24, INT32_MAX);
    p.zOff = fToFix(proj_.m[14], 24, INT32_MAX);
    for (int i = 0; i < 16; i++) {
      p.m[i] = fToFix(proj_.m[i], MAT_SHIFT, INT32_MAX);
    }
    projQDirty_ = false;
  }
}

// Project a view-space point (16.16) to the screen (16.16 px), the NDC depth
// (8.24) and 1/w (Q26). Returns false when w <= 0.
bool Graphics3D::project(ViewPos view, ShadedVertex &out) const {
  const ProjQ &p = projQ_;
  const int32_t vx = view.x.raw, vy = view.y.raw, vz = view.z.raw;
  int32_t sx, sy, z, invW;
  switch ((ProjKind)p.kind) {
    case ProjKind::PERSPECTIVE: {
      const int32_t w = -vz;
      if (w <= 0) return false;
      invW = divQ(1, w, IW_SHIFT + FP_SHIFT, INT32_MAX);  // 2^26 / (w units)
      const int64_t xr = clampFix((arch::mul64(vx, invW)) >> IW_SHIFT, 1 << 27);
      const int64_t yr = clampFix((arch::mul64(vy, invW)) >> IW_SHIFT, 1 << 27);
      sx = clampFix(p.cx + (arch::mul64((int32_t)xr, p.fx) >> 8), SCREEN_MAX);
      sy = clampFix(p.cy - (arch::mul64((int32_t)yr, p.fy) >> 8), SCREEN_MAX);
      z = clampFix((int64_t)p.zA + ((arch::mul64(p.zB, invW)) >>
                                    (FP_SHIFT + IW_SHIFT - 24)),
                   Z_MAX_FP);
      break;
    }
    case ProjKind::ORTHOGRAPHIC: {
      sx = clampFix(((arch::mul64(vx, p.sxScale)) >> 16) + p.sxOff, SCREEN_MAX);
      sy = clampFix(((arch::mul64(vy, p.syScale)) >> 16) + p.syOff, SCREEN_MAX);
      z = clampFix(((arch::mul64(vz, p.zScale)) >> FP_SHIFT) + p.zOff,
                   Z_MAX_FP);
      invW = 1 << IW_SHIFT;
      break;
    }
    default: {
      // Any matrix: Q18 entries on a 16.16 point
      auto row = [&](int r) -> int64_t {
        return ((arch::mul64(p.m[r], vx) + arch::mul64(p.m[4 + r], vy) +
                 arch::mul64(p.m[8 + r], vz)) >>
                MAT_SHIFT) +
               ((int64_t)p.m[12 + r] >> (MAT_SHIFT - FP_SHIFT));
      };
      const int64_t cx = row(0), cy = row(1), cz = row(2), w = row(3);
      if (w <= 0) return false;
      const int32_t rx = divQ(cx, w, FP_SHIFT, 1 << 27);
      const int32_t ry = divQ(cy, w, FP_SHIFT, 1 << 27);
      sx = clampFix(p.cx + ((arch::mul64(rx, screenW_)) >> 1), SCREEN_MAX);
      sy = clampFix(p.cy - ((arch::mul64(ry, screenH_)) >> 1), SCREEN_MAX);
      z = divQ(cz, w, 24, Z_MAX_FP);
      invW = divQ(1, w, IW_SHIFT + FP_SHIFT, INT32_MAX);
      break;
    }
  }
  out.sx = screen_t::fromRaw(sx);
  out.sy = screen_t::fromRaw(sy);
  out.z = depth_t::fromRaw(z);
  out.invW = invw_t::fromRaw(invW);
  return true;
}

// The current matrix (Q18 / 16.16) on a 16.16 position -> view space 16.16
static inline ViewPos transformQ(const MatQ &m, const int32_t p[3]) {
  const int32_t px = p[0], py = p[1], pz = p[2];
  int32_t vx, vy, vz;
  vx = (int32_t)(((arch::mul64(m.r[0], px) + arch::mul64(m.r[3], py) +
                   arch::mul64(m.r[6], pz)) >>
                  MAT_SHIFT) +
                 m.t[0]);
  vy = (int32_t)(((arch::mul64(m.r[1], px) + arch::mul64(m.r[4], py) +
                   arch::mul64(m.r[7], pz)) >>
                  MAT_SHIFT) +
                 m.t[1]);
  vz = (int32_t)(((arch::mul64(m.r[2], px) + arch::mul64(m.r[5], py) +
                   arch::mul64(m.r[8], pz)) >>
                  MAT_SHIFT) +
                 m.t[2]);
  return {view_t::fromRaw(vx), view_t::fromRaw(vy), view_t::fromRaw(vz)};
}

// A material color (0..1, Q8) times the vertex color, as 8.8 of 0..255
static inline vcolor_t vertexColorQ(int32_t unitQ8, uint32_t c8,
                                    bool useVertex, bool add,
                                    int32_t alpha256) {
  int32_t r = unitQ8 * 255;  // Q8 of 0..1 -> 8.8 of 0..255
  if (useVertex)
    r = (int32_t)(arch::mul64(r, (int32_t)(c8 * 257)) >> 16);  // x c / 255
  if (add) r = (int32_t)((arch::mul64(r, alpha256)) >> 8);
  return vcolor_t::fromRaw(clampColorFP(r));
}

#else
void Graphics3D::refreshFixed() {}

// Project a view-space point to the screen. Returns false when w <= 0.
// The projection matrices built by the two setters are sparse, so only their
// non-zero elements are used.
bool Graphics3D::project(ViewPos p, ShadedVertex &out) const {
  const float *m = proj_.m;
  float cx, cy, cz, w;
  switch (projKind_) {
    case ProjKind::PERSPECTIVE:
      cx = m[0] * p.x;
      cy = m[5] * p.y;
      cz = m[10] * p.z + m[14];
      w = -p.z;
      break;
    case ProjKind::ORTHOGRAPHIC:
      cx = m[0] * p.x + m[12];
      cy = m[5] * p.y + m[13];
      cz = m[10] * p.z + m[14];
      w = 1.0f;
      break;
    default: {
      vec3f c = proj_.transformPoint4(p, w);
      cx = c.x;
      cy = c.y;
      cz = c.z;
      break;
    }
  }
  if (w <= 0.0f) return false;
  const float invW = 1.0f / w;
  out.sx = (cx * invW * 0.5f + 0.5f) * screenW_;
  out.sy = (0.5f - cy * invW * 0.5f) * screenH_;
  out.z = cz * invW;
  out.invW = invW;
  return true;
}
#endif  // SHAPOGFX3D_FIXED_POINT

// Light direction in model space. Possible when the upper 3x3 of the model
// matrix is a rotation times a uniform scale (columns orthogonal and of equal
// length); then dot(n, out) equals the diffuse factor of the normalized
// view-space normal for a unit model-space normal n. Returns false otherwise.
static bool lightToModelSpace(const mat4f &m, const vec3f &lightDirView,
                              vec3f &out) {
  const vec3f c0 = {m.m[0], m.m[1], m.m[2]};
  const vec3f c1 = {m.m[4], m.m[5], m.m[6]};
  const vec3f c2 = {m.m[8], m.m[9], m.m[10]};
  const float l0 = dot(c0, c0), l1 = dot(c1, c1), l2 = dot(c2, c2);
  if (l0 <= 0.0f) return false;
  const float tol = l0 * 1e-3f;
  if (std::fabs(l1 - l0) > tol || std::fabs(l2 - l0) > tol) return false;
  if (std::fabs(dot(c0, c1)) > tol || std::fabs(dot(c1, c2)) > tol ||
      std::fabs(dot(c0, c2)) > tol)
    return false;
  const float inv = 1.0f / std::sqrt(l0);
  const vec3f L = -lightDirView;
  out = {dot(c0, L) * inv, dot(c1, L) * inv, dot(c2, L) * inv};
  return true;
}

#if !SHAPOGFX3D_FIXED_POINT
inline vec3f Graphics3D::litColor(const Vertex &in, float d,
                                  const Material &mat) const {
  float r, g, b;
  if (envEnabled_ || lightEnabled_) {
    r = g = b = 0.0f;
    if (envEnabled_) {
      r += mat.ambient.r * envCol_.r;
      g += mat.ambient.g * envCol_.g;
      b += mat.ambient.b * envCol_.b;
    }
    if (lightEnabled_ && d > 0.0f) {
      r += mat.diffuse.r * lightCol_.r * d;
      g += mat.diffuse.g * lightCol_.g * d;
      b += mat.diffuse.b * lightCol_.b * d;
    }
  } else {
    r = mat.diffuse.r;
    g = mat.diffuse.g;
    b = mat.diffuse.b;
  }
  if (mat.flags & MaterialFlags::VERTEX_COLOR) {
    r *= gfx2d::colorR(in.color) * (1.0f / 255.0f);
    g *= gfx2d::colorG(in.color) * (1.0f / 255.0f);
    b *= gfx2d::colorB(in.color) * (1.0f / 255.0f);
  }
  if (mat.blendMode == BlendMode::ADD) {
    // Additive blending just adds (color x opacity), so pre-multiply here
    float a = clamp01(mat.diffuse.a);
    r *= a;
    g *= a;
    b *= a;
  }
  return {r, g, b};
}
#endif

// What the two builds compute differently for a vertex: the same steps on
// floats, or with SHAPOGFX3D_FIXED_POINT on integers in the formats of the
// fixed-point stage. shadeVertex() and unlitVertex() below put them together.
#if SHAPOGFX3D_FIXED_POINT
#if SHAPOGFX3D_TEXTURE && !SHAPOGFX3D_ENV_MAP_DISC
// atan2(y, x) of two numbers up to 2^15 in 1/65536 of a turn (-32768..32768),
// to about 7 of them (0.04 degrees)
static inline int32_t atan2Turn(int32_t y, int32_t x) {
  const int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
  const int32_t hi = std::max(ax, ay), lo = std::min(ax, ay);
  if (hi == 0) return 0;
  const int32_t t = (int32_t)(((uint32_t)lo << 15) / (uint32_t)hi);
  const int32_t t2 = (t * t) >> 15;
  // t (0.995354 - 0.288679 t^2 + 0.079331 t^4) / 2 pi
  const int32_t p = 10382 + (((-3011 + ((827 * t2) >> 15)) * t2) >> 15);
  int32_t a = (p * t + (1 << 14)) >> 15;
  if (ay > ax) a = 16384 - a;
  if (x < 0) a = 32768 - a;
  return y < 0 ? -a : a;
}

// acos(y) of a Q15 number in 1/65536 of half a turn (0..65536)
static inline int32_t acosHalfTurn(int32_t y) {
  const int32_t a = std::min<int32_t>(y < 0 ? -y : y, 1 << 15);
  const int32_t r = (int32_t)isqrt32((uint32_t)((1 << 15) - a) << 15);
  // sqrt(1 - a) (1.5707288 - 0.2121144 a + 0.0742610 a^2 - 0.0187293 a^3) / pi
  int32_t p = 1549 - ((391 * a) >> 15);
  p = -4425 + ((p * a) >> 15);
  p = 32767 + ((p * a) >> 15);
  const int32_t v = (int32_t)(((uint32_t)p * (uint32_t)r + (1 << 14)) >> 15);
  return y < 0 ? 65536 - v : v;
}
#endif

struct detail::VertexStage {
  const Graphics3D &g;

  // (separate members, not an array: a core without block moves would call
  // memset() and memcpy() for one, per vertex)
  struct Normal {
    int32_t x = 0, y = 0, z = 0;  // Q15
  };
  using diffuse_t = int32_t;  // Q15

  ViewPos viewPosition(const VertexQ &in) const {
    return transformQ(g.curQ_, in.p);
  }

  // The unit normal in view space, of a normal in Q15
  Normal viewNormal(const VertexQ &in) const { return viewNormal(in.n); }
  Normal viewNormal(const int32_t *nq) const {
    const MatQ &m = g.curQ_;
    int32_t n[3];
    normalizeQ15((arch::mul64(m.r[0], nq[0]) + arch::mul64(m.r[3], nq[1]) +
                  arch::mul64(m.r[6], nq[2])) >>
                     MAT_SHIFT,
                 (arch::mul64(m.r[1], nq[0]) + arch::mul64(m.r[4], nq[1]) +
                  arch::mul64(m.r[7], nq[2])) >>
                     MAT_SHIFT,
                 (arch::mul64(m.r[2], nq[0]) + arch::mul64(m.r[5], nq[1]) +
                  arch::mul64(m.r[8], nq[2])) >>
                     MAT_SHIFT,
                 n);
    return {n[0], n[1], n[2]};
  }

  // The diffuse factor, from the view-space normal or from the vertex's own
  // and the light in model space (PrimSetup::lightModel)
  diffuse_t diffuse(const Normal &n) const {
    const LightQ &l = g.lightQ_;
    return -(int32_t)((arch::mul64(n.x, l.dir[0]) + arch::mul64(n.y, l.dir[1]) +
                       arch::mul64(n.z, l.dir[2])) >>
                      NORMAL_SHIFT);
  }
  diffuse_t diffuse(const VertexQ &in, const PrimSetup &ps) const {
    return (int32_t)((arch::mul64(in.n[0], ps.lightModelQ[0]) +
                      arch::mul64(in.n[1], ps.lightModelQ[1]) +
                      arch::mul64(in.n[2], ps.lightModelQ[2])) >>
                     LIGHT_SHIFT);
  }

#if SHAPOGFX3D_TEXTURE
  static bool textured(const PrimSetup &ps) { return ps.texWq != 0; }

  void vertexTexel(const VertexQ &in, const PrimSetup &ps,
                   ShadedVertex &sv) const {
    sv.u = texel_t::fromRaw(clampFix(arch::mul64(in.u, ps.texWq), TEX_MAX_FP));
    sv.v = texel_t::fromRaw(clampFix(arch::mul64(in.v, ps.texHq), TEX_MAX_FP));
  }

  // Environment map UV from the reflection of the view vector:
  // R = I - 2 (n . I) n with I the unit vector from the eye to the
  // vertex, so a flat face still varies across itself under perspective.
  void envTexel(const ViewPos &view, const Normal &normal, const PrimSetup &ps,
                ShadedVertex &sv) const {
    int32_t uv[2];
    envUV(view, normal, uv);
    sv.u = texel_t::fromRaw(clampFix(arch::mul64(uv[0], ps.texWq), TEX_MAX_FP));
    sv.v = texel_t::fromRaw(clampFix(arch::mul64(uv[1], ps.texHq), TEX_MAX_FP));
#if !SHAPOGFX3D_ENV_MAP_DISC
    sv.v = envClampV(sv.v, ps);
#endif
  }
#if !SHAPOGFX3D_ENV_MAP_DISC
  // The rows do not wrap: half a texel off the top and the bottom edge, where
  // the interpolation would reach the row of the opposite pole
  static texel_t envClampV(texel_t v, const PrimSetup &ps) {
    constexpr int32_t HALF = 1 << (FP_SHIFT - 1);
    const int32_t top = (ps.texHq << FP_SHIFT) - HALF;
    return texel_t::fromRaw(std::min(std::max(v.raw, HALF), top));
  }
#endif
  // The texture coordinates of the map, 16.16
  void envUV(const ViewPos &view, const Normal &normal, int32_t uv[2]) const {
    const int32_t n[3] = {normal.x, normal.y, normal.z};
    int32_t i[3], r[3], w[3];
    normalizeQ15(view.x.raw, view.y.raw, view.z.raw, i);
    const int32_t ni2 =
        (int32_t)((arch::mul64(n[0], i[0]) + arch::mul64(n[1], i[1]) +
                   arch::mul64(n[2], i[2])) >>
                  (NORMAL_SHIFT - 1));
    for (int k = 0; k < 3; k++) {
      r[k] = i[k] - (int32_t)(arch::mul64(ni2, n[k]) >> NORMAL_SHIFT);
    }
    // In the world's axes, then the map's projection, envMapUV()
    for (int k = 0; k < 3; k++) {
      w[k] = (int32_t)((arch::mul64(r[0], g.envAxesQ_[k][0]) +
                        arch::mul64(r[1], g.envAxesQ_[k][1]) +
                        arch::mul64(r[2], g.envAxesQ_[k][2])) >>
                       NORMAL_SHIFT);
    }
#if !SHAPOGFX3D_ENV_MAP_DISC
    uv[0] = (1 << 15) + atan2Turn(w[2], w[0]);
    uv[1] = acosHalfTurn(w[1]);
#else
    // 0.5 + 0.5 h with h the unit vector along (R.x, R.z, 1 - R.y); (h + 1) /
    // 2 in Q16 is h + 1 in Q15
    int32_t h[3];
    const int32_t ry = (1 << NORMAL_SHIFT) - w[1];
    if ((w[0] | w[2] | ry) == 0) w[2] = 1;  // straight up: on the rim
    normalizeQ15(w[0], w[2], ry, h);
    uv[0] = h[0] + (1 << NORMAL_SHIFT);
    uv[1] = h[1] + (1 << NORMAL_SHIFT);
#endif
  }
#endif

  // The lit color of the vertex. Colors are Q8 of 0..1 here and become 8.8
  // of 0..255 in vertexColorQ().
  void litColor(const VertexQ &in, diffuse_t d, const PrimSetup &ps,
                ShadedVertex &sv) const {
    const LightQ &l = g.lightQ_;
    auto channel = [&](int k) -> int32_t {
      if (!ps.lit) return ps.dif[k];
      int32_t c = 0;
      if (g.envEnabled_) c += (ps.amb[k] * l.env[k]) >> COLOR_SHIFT;
      if (g.lightEnabled_ && d > 0) {
        c += (int32_t)(arch::mul64((int32_t)(arch::mul64(ps.dif[k], l.col[k]) >>
                                             COLOR_SHIFT),
                                   d) >>
                       NORMAL_SHIFT);
      }
      return c;
    };
    sv.r = vertexColorQ(channel(0), gfx2d::colorR(in.color), ps.vertexColor,
                        ps.add, ps.alpha256);
    sv.g = vertexColorQ(channel(1), gfx2d::colorG(in.color), ps.vertexColor,
                        ps.add, ps.alpha256);
    sv.b = vertexColorQ(channel(2), gfx2d::colorB(in.color), ps.vertexColor,
                        ps.add, ps.alpha256);
  }

#if SHAPOGFX3D_SHADER
  // A vertex shader's input and what it returns: scalar is 16.16
  static VertexIn shaderInput(const VertexQ &in) {
    return {{scalar::fromRaw(in.p[0]), scalar::fromRaw(in.p[1]),
             scalar::fromRaw(in.p[2])},
            {scalar::fromRaw(in.n[0] * (1 << (16 - NORMAL_SHIFT))),
             scalar::fromRaw(in.n[1] * (1 << (16 - NORMAL_SHIFT))),
             scalar::fromRaw(in.n[2] * (1 << (16 - NORMAL_SHIFT)))},
            {scalar::fromRaw(in.u), scalar::fromRaw(in.v)},
            in.color};
  }
  static VertexQ stageVertex(const VertexIn &in) {
    return {{in.position.x.raw, in.position.y.raw, in.position.z.raw},
            {in.normal.x.raw >> (16 - NORMAL_SHIFT),
             in.normal.y.raw >> (16 - NORMAL_SHIFT),
             in.normal.z.raw >> (16 - NORMAL_SHIFT)},
            in.uv.x.raw,
            in.uv.y.raw,
            in.color};
  }
  ViewPos shaderView(const VertexOut &vo) const {
    const int32_t p[3] = {vo.position.x.raw, vo.position.y.raw,
                          vo.position.z.raw};
    const ViewPos v = transformQ(g.curQ_, p);
    return {v.x + vo.viewOffset.x, v.y + vo.viewOffset.y,
            v.z + vo.viewOffset.z};
  }
  // 0..1 to 0..255 in 8.8
  static vcolor_t shaderChannel(scalar c) {
    const int32_t unit = c.raw < 0 ? 0 : (c.raw > 65536 ? 65536 : c.raw);
    return vcolor_t::fromRaw((unit * 255) >> (16 - COLOR_SHIFT));
  }
#if SHAPOGFX3D_TEXTURE
  static void shaderTexel(const vec2s &uv, const PrimSetup &ps,
                          ShadedVertex &sv) {
    sv.u = texel_t::fromRaw(clampFix(arch::mul64(uv.x.raw, ps.texWq), TEX_MAX_FP));
    sv.v = texel_t::fromRaw(clampFix(arch::mul64(uv.y.raw, ps.texHq), TEX_MAX_FP));
#if !SHAPOGFX3D_ENV_MAP_DISC
    if (ps.envMap) sv.v = envClampV(sv.v, ps);
#endif
  }
#endif
#endif

  // The color of a vertex of a line or a point
  // The color of a vertex of a line or a point (the material's, as the
  // primitive's setup converted it: no float operation per vertex)
  static void unlitColor(const VertexQ &in, const PrimSetup &ps,
                         UnlitVertex &out) {
    out.r = vertexColorQ(ps.dif[0], gfx2d::colorR(in.color), ps.vertexColor,
                         ps.add, ps.alpha256);
    out.g = vertexColorQ(ps.dif[1], gfx2d::colorG(in.color), ps.vertexColor,
                         ps.add, ps.alpha256);
    out.b = vertexColorQ(ps.dif[2], gfx2d::colorB(in.color), ps.vertexColor,
                         ps.add, ps.alpha256);
  }
};
#else
#if SHAPOGFX3D_TEXTURE
// envMapUV() of the renderer
#if SHAPOGFX3D_ENV_MAP_DISC
static inline vec2f envProject(const vec3f &d) { return envMapUV(d); }
#else
// atan(t) / 2 pi for 0 <= t <= 1, to 1e-4 (0.04 degrees)
static inline float atanTurn(float t) {
  const float t2 = t * t;
  return t * (0.158415f + t2 * (-0.0459447f + t2 * 0.0126259f));
}
// The same with polynomials in place of atan2() and acos(): one division and
// one square root, good to 0.04 degrees
static inline vec2f envProject(const vec3f &d) {
  const float ax = std::fabs(d.x), az = std::fabs(d.z);
  float a = 0.0f;
  if (az > ax) {
    a = 0.25f - atanTurn(ax / az);
  } else if (ax > 0.0f) {
    a = atanTurn(az / ax);
  }
  if (d.x < 0.0f) a = 0.5f - a;
  const float y = std::fmin(std::fabs(d.y), 1.0f);
  const float p = std::sqrt(1.0f - y) *
                  (0.499978f +
                   y * (-0.0675181f + y * (0.0236380f - y * 0.00596172f)));
  return {d.z < 0.0f ? 0.5f - a : 0.5f + a, d.y < 0.0f ? 1.0f - p : p};
}
#endif
#endif

struct detail::VertexStage {
  const Graphics3D &g;

  using Normal = vec3f;
  using diffuse_t = float;

  ViewPos viewPosition(const Vertex &in) const {
    return g.cur_.transformPoint(in.position);
  }
  Normal viewNormal(const Vertex &in) const {
    return normalize(g.cur_.transformDir(in.normal));
  }
  diffuse_t diffuse(const Normal &n) const { return dot(n, -g.lightDir_); }
  diffuse_t diffuse(const Vertex &in, const PrimSetup &ps) const {
    return dot(in.normal, ps.lightModel);
  }

#if SHAPOGFX3D_TEXTURE
  static bool textured(const PrimSetup &ps) { return ps.texW > 0; }
  void vertexTexel(const Vertex &in, const PrimSetup &ps,
                   ShadedVertex &sv) const {
    sv.u = in.uv.x * ps.texW;
    sv.v = in.uv.y * ps.texH;
  }
  void envTexel(const ViewPos &view, const Normal &n, const PrimSetup &ps,
                ShadedVertex &sv) const {
    const vec3f r = reflect(normalize(view), n);
    const vec2f uv = envProject(
        {dot(r, g.envAxes_[0]), dot(r, g.envAxes_[1]), dot(r, g.envAxes_[2])});
    sv.u = uv.x * ps.texW;
    sv.v = uv.y * ps.texH;
#if !SHAPOGFX3D_ENV_MAP_DISC
    sv.v = envClampV(sv.v, ps);
#endif
  }
#if !SHAPOGFX3D_ENV_MAP_DISC
  // The rows do not wrap: half a texel off the top and the bottom edge, where
  // the interpolation would reach the row of the opposite pole
  static float envClampV(float v, const PrimSetup &ps) {
    return clampf(v, 0.5f, ps.texH - 0.5f);
  }
#endif
#endif

  void litColor(const Vertex &in, diffuse_t d, const PrimSetup &ps,
                ShadedVertex &sv) const {
    const vec3f c = g.litColor(in, d, *ps.mat);
    sv.r = clamp01(c.x) * 255.0f;
    sv.g = clamp01(c.y) * 255.0f;
    sv.b = clamp01(c.z) * 255.0f;
  }

#if SHAPOGFX3D_SHADER
  static const VertexIn &shaderInput(const Vertex &in) { return in; }
  ViewPos shaderView(const VertexOut &vo) const {
    return g.cur_.transformPoint(vo.position) + vo.viewOffset;
  }
  static vcolor_t shaderChannel(scalar c) { return clamp01(c) * 255.0f; }
#if SHAPOGFX3D_TEXTURE
  static void shaderTexel(const vec2s &uv, const PrimSetup &ps,
                          ShadedVertex &sv) {
    sv.u = uv.x * ps.texW;
    sv.v = uv.y * ps.texH;
#if !SHAPOGFX3D_ENV_MAP_DISC
    if (ps.envMap) sv.v = envClampV(sv.v, ps);
#endif
  }
#endif
#endif

  static void unlitColor(const Vertex &in, const PrimSetup &ps,
                         UnlitVertex &out) {
    const Material *mat = ps.mat;
    float r = mat->diffuse.r, g = mat->diffuse.g, b = mat->diffuse.b;
    if (mat->flags & MaterialFlags::VERTEX_COLOR) {
      r *= gfx2d::colorR(in.color) * (1.0f / 255.0f);
      g *= gfx2d::colorG(in.color) * (1.0f / 255.0f);
      b *= gfx2d::colorB(in.color) * (1.0f / 255.0f);
    }
    if (mat->blendMode == BlendMode::ADD) {
      float a = clamp01(mat->diffuse.a);
      r *= a, g *= a, b *= a;
    }
    out.r = clamp01(r) * 255.0f;
    out.g = clamp01(g) * 255.0f;
    out.b = clamp01(b) * 255.0f;
  }
};
#endif

#if SHAPOGFX3D_DEPTH_MAP
static inline float viewFloat(float v) { return v; }
#if SHAPOGFX3D_FIXED_POINT
static inline float viewFloat(view_t v) { return v.toFloat(); }
#endif

// The position of a vertex at `view` in the depth map (CachedVertex::map);
// true when the triangles go into the map alone, so that the vertex needs
// nothing more
inline bool Graphics3D::mapVertex(const ViewPos &view, CachedVertex &out) const {
  out.mapOk = false;
  if (!depthMapOpen_) return false;
  if (depthMapFlags_ & DepthMapFlags::WRITE) {
    out.mapOk = depthMapVertex(viewFloat(view.x), viewFloat(view.y),
                               viewFloat(view.z), out.map);
  }
  return (depthMapFlags_ & DepthMapFlags::MAP_ONLY) != 0;
}
#endif

void Graphics3D::shadeVertex(const StageVertex &in, const PrimSetup &ps,
                             CachedVertex &out) const {
  const VertexStage stage = {*this};
  out.ok = false;
  const ViewPos view = stage.viewPosition(in);
#if SHAPOGFX3D_DEPTH_MAP
  if (mapVertex(view, out)) return;  // for the depth map only
#endif
  // Triangles crossing or in front of the near plane are dropped
  if (view.z > nearViewOf(projQ_, zNear_)) return;
  ShadedVertex &sv = out.sv;
  if (!project(view, sv)) return;

  VertexStage::diffuse_t d = 0;  // diffuse factor
  VertexStage::Normal n{};
  if (ps.viewNormal) {
    n = stage.viewNormal(in);
    if (lightEnabled_) d = stage.diffuse(n);
  } else if (lightEnabled_) {
    d = stage.diffuse(in, ps);
  }

#if SHAPOGFX3D_TEXTURE
  if (!VertexStage::textured(ps)) {
    sv.u = sv.v = texel_t(0);
  } else if (ps.envMap) {
    stage.envTexel(view, n, ps, sv);
  } else {
    stage.vertexTexel(in, ps, sv);
  }
#endif

  // Gouraud shading: lighting is evaluated per vertex
  stage.litColor(in, d, ps, sv);

  out.viewZ = view.z;
  out.outside = Outside::UNKNOWN;
  out.ok = true;
}

#if SHAPOGFX3D_UNLIT
void Graphics3D::unlitVertex(const StageVertex &in, const PrimSetup &ps,
                             UnlitVertex &out) const {
  out.view = VertexStage{*this}.viewPosition(in);
  VertexStage::unlitColor(in, ps, out);
}
#endif

// ---------------------------------------------------------------------------
// Vertex shaders

// What Shader::scalarTag refers to (shader.hpp)
const char detail::SHAPOGFX3D_SCALAR_TAG = 0;

#if SHAPOGFX3D_SHADER

// Shaders compute with scalar (scalar.hpp): the stage's own numbers in
// either build, so nothing is converted on the way in or out
void Graphics3D::shadeVertexCustom(const StageVertex &in, uint16_t index,
                                   const VertexBuffer &vb,
                                   const PrimSetup &ps,
                                   CachedVertex &out) const {
  const VertexStage stage = {*this};
  out.ok = false;
  const Shader &shader = *ps.mat->shader;
  const VertexShaderContext ctx(*this, ps, *ps.mat, cur_, shader.user, vb);
  const VertexIn &vin = VertexStage::shaderInput(in);
  VertexOut vo = {vin.position, {0, 0, 0}, {1, 1, 1}, vin.uv};
  shader.vertex(ctx, vin, index, vo);

  const ViewPos view = stage.shaderView(vo);
#if SHAPOGFX3D_DEPTH_MAP
  if (mapVertex(view, out)) return;  // for the depth map only
#endif
  // Triangles crossing or in front of the near plane are dropped
  if (!(view.z <= nearViewOf(projQ_, zNear_))) return;
  ShadedVertex &sv = out.sv;
  if (!project(view, sv)) return;
  sv.r = VertexStage::shaderChannel(vo.color.x);
  sv.g = VertexStage::shaderChannel(vo.color.y);
  sv.b = VertexStage::shaderChannel(vo.color.z);
#if SHAPOGFX3D_TEXTURE
  VertexStage::shaderTexel(vo.uv, ps, sv);
#endif
  out.viewZ = view.z;
  out.outside = Outside::UNKNOWN;
  out.ok = true;
}

#if SHAPOGFX3D_FIXED_POINT
vec3s VertexShaderContext::viewPosition(const vec3s &p) const {
  const int32_t raw[3] = {p.x.raw, p.y.raw, p.z.raw};
  const ViewPos v = transformQ(gfx_.curQ_, raw);
  return {v.x, v.y, v.z};
}

static inline vec3s unitVec3s(const VertexStage::Normal &n) {
  return {scalar::fromRaw(n.x * (1 << (16 - NORMAL_SHIFT))),
          scalar::fromRaw(n.y * (1 << (16 - NORMAL_SHIFT))),
          scalar::fromRaw(n.z * (1 << (16 - NORMAL_SHIFT)))};
}

vec3s VertexShaderContext::viewNormal(const vec3s &n) const {
  const int32_t nq[3] = {n.x.raw >> (16 - NORMAL_SHIFT),
                         n.y.raw >> (16 - NORMAL_SHIFT),
                         n.z.raw >> (16 - NORMAL_SHIFT)};
  return unitVec3s(VertexStage{gfx_}.viewNormal(nq));
}

vec3s VertexShaderContext::shade(const VertexIn &in) const {
  const VertexStage stage = {gfx_};
  const VertexQ q = VertexStage::stageVertex(in);
  VertexStage::diffuse_t d = 0;
  if (gfx_.lightEnabled_) {
    d = setup_.viewNormal ? stage.diffuse(stage.viewNormal(q))
                          : stage.diffuse(q, setup_);
  }
  ShadedVertex sv;
  stage.litColor(q, d, setup_, sv);
  // 0..255 in 8.8 to 0..1: x 65536 / 65280
  auto unit = [](vcolor_t c) { return scalar::fromRaw((c.raw * 257) >> 8); };
  return {unit(sv.r), unit(sv.g), unit(sv.b)};
}

vec2s VertexShaderContext::environmentUV(const VertexIn &in) const {
#if SHAPOGFX3D_TEXTURE
  const VertexStage stage = {gfx_};
  const VertexQ q = VertexStage::stageVertex(in);
  int32_t uv[2];
  stage.envUV(stage.viewPosition(q), stage.viewNormal(q), uv);
  return {scalar::fromRaw(uv[0]), scalar::fromRaw(uv[1])};
#else
  return in.uv;
#endif
}

vec3s VertexShaderContext::parallelLight() const {
  if (!gfx_.lightEnabled_) return {0, 0, 0};
  const int32_t *c = gfx_.lightQ_.col;  // Q8
  return {scalar::fromRaw(c[0] * 256), scalar::fromRaw(c[1] * 256),
          scalar::fromRaw(c[2] * 256)};
}
vec3s VertexShaderContext::parallelLightDir() const {
  const int32_t *d = gfx_.lightQ_.dir;
  return {scalar::fromRaw(d[0] * (1 << (16 - NORMAL_SHIFT))),
          scalar::fromRaw(d[1] * (1 << (16 - NORMAL_SHIFT))),
          scalar::fromRaw(d[2] * (1 << (16 - NORMAL_SHIFT)))};
}
vec3s VertexShaderContext::environmentLight() const {
  if (!gfx_.envEnabled_) return {0, 0, 0};
  const int32_t *c = gfx_.lightQ_.env;  // Q8
  return {scalar::fromRaw(c[0] * 256), scalar::fromRaw(c[1] * 256),
          scalar::fromRaw(c[2] * 256)};
}
#else
vec3s VertexShaderContext::shade(const VertexIn &in) const {
  float d = 0.0f;
  if (gfx_.lightEnabled_) {
    d = setup_.viewNormal ? dot(viewNormal(in.normal), -gfx_.lightDir_)
                          : dot(in.normal, setup_.lightModel);
  }
  return gfx_.litColor(in, d, material);
}

vec2s VertexShaderContext::environmentUV(const VertexIn &in) const {
  const vec3f r = reflect(normalize(viewPosition(in.position)),
                          viewNormal(in.normal));
  const vec3f *const ax = gfx_.envAxes_;
  return envProject({dot(r, ax[0]), dot(r, ax[1]), dot(r, ax[2])});
}

vec3s VertexShaderContext::parallelLight() const {
  if (!gfx_.lightEnabled_) return {0, 0, 0};
  return {gfx_.lightCol_.r, gfx_.lightCol_.g, gfx_.lightCol_.b};
}
vec3s VertexShaderContext::parallelLightDir() const { return gfx_.lightDir_; }
vec3s VertexShaderContext::environmentLight() const {
  if (!gfx_.envEnabled_) return {0, 0, 0};
  return {gfx_.envCol_.r, gfx_.envCol_.g, gfx_.envCol_.b};
}
#endif

// The handle of a span shader in this scene: its place in shaders_ plus 1,
// taken at its first use. 0, the standard rasterizer, without one or when
// the table is full.
uint8_t Graphics3D::shaderHandle(const Shader *shader) {
  if (!shader || !shader->span) return 0;
  static_assert(sizeof(shaders_) / sizeof(shaders_[0]) == SPAN_SHADER_MAX,
                "table of the span shaders");
  for (int i = 0; i < shaderCount_; i++) {
    if (shaders_[i] == shader) return (uint8_t)(i + 1);
  }
  if (shaderCount_ >= SPAN_SHADER_MAX) {
    shadersDropped_++;
    return 0;
  }
  shaders_[shaderCount_++] = shader;
  return shaderCount_;
}

#else

// Never called by a library without shaders, but the shaders of a scene that
// is drawn without them refer to these
vec3s VertexShaderContext::shade(const VertexIn &) const { return {1, 1, 1}; }
vec2s VertexShaderContext::environmentUV(const VertexIn &in) const {
  return in.uv;
}
vec3s VertexShaderContext::parallelLight() const { return {0, 0, 0}; }
vec3s VertexShaderContext::parallelLightDir() const { return {0, 0, -1}; }
vec3s VertexShaderContext::environmentLight() const { return {0, 0, 0}; }
#if SHAPOGFX3D_FIXED_POINT
vec3s VertexShaderContext::viewPosition(const vec3s &p) const { return p; }
vec3s VertexShaderContext::viewNormal(const vec3s &n) const { return n; }
#endif
void SpanShaderContext::drawStandard(const SpanArgs &) const {}

#endif

// ---------------------------------------------------------------------------
// Primitive setup
//
// Triangles, lines and points become records in the same integer format in
// both builds; only the arithmetic that gets them there differs.

static inline uint8_t materialAlpha64(const Material *mat) {
#if !SHAPOGFX3D_BLEND
  (void)mat;
  return 64;  // translucency compiled out: everything is opaque
#else
  return (uint8_t)((mat->blendMode == BlendMode::NONE)
                       ? 64
                       : (int)(clamp01(mat->diffuse.a) * 64.0f + 0.5f));
#endif
}

// Construct the record layout selected by `depth`, `smooth` and `tex` in the
// reserved memory, copy the header into it and let `fill` write the optional
// attributes. `fill` is a generic lambda: the record type reaches it as the
// type of its argument, so it can pick the attributes this layout has with
// `if constexpr`. Layouts the configuration never selects are not compiled.
template <bool D, bool G, bool T, typename F>
static inline void makeRec(uint8_t *rec, const TriHead &h, const F &fill) {
  TriRec<D, G, T> &t = *::new (rec) TriRec<D, G, T>;
  static_cast<TriHead &>(t) = h;
  fill(t);
}
template <bool D, bool G, typename F>
static inline void makeRecT(uint8_t *rec, const TriHead &h, bool tex,
                            const F &fill) {
#if SHAPOGFX3D_TEXTURE
  if (tex) return makeRec<D, G, true>(rec, h, fill);
#else
  (void)tex;
#endif
  makeRec<D, G, false>(rec, h, fill);
}
template <bool D, typename F>
static inline void makeRecG(uint8_t *rec, const TriHead &h, bool smooth,
                            bool tex, const F &fill) {
#if SHAPOGFX3D_GOURAUD
  if (smooth) return makeRecT<D, true>(rec, h, tex, fill);
#else
  (void)smooth;
#endif
  makeRecT<D, false>(rec, h, tex, fill);
}
template <typename F>
static inline void makeRecord(uint8_t *rec, const TriHead &h, bool depth,
                              bool smooth, bool tex, const F &fill) {
  if (depth) return makeRecG<true>(rec, h, smooth, tex, fill);
  makeRecG<false>(rec, h, smooth, tex, fill);
}

// |gradient| of a plane, any format. A steeper one (a sliver seen edge on)
// makes the plane constant, which keeps every evaluation within 32 bits.
static constexpr int32_t GRAD_LIMIT = 1 << 30;

// Which planes a primitive needs (masks of the attribute indices)
static constexpr uint32_t ATTR_Z = 1u << A_Z;
static constexpr uint32_t ATTR_RGB = (1u << A_R) | (1u << A_G) | (1u << A_B);
#if SHAPOGFX3D_PERSPECTIVE >= 1
static constexpr uint32_t ATTR_TEX = (1u << A_T0) | (1u << A_T1) | (1u << A_T2);
#else
static constexpr uint32_t ATTR_TEX = (1u << A_T0) | (1u << A_T1);
#endif
static inline uint32_t attrMask(bool depth, bool smooth, bool textured) {
  return (depth ? ATTR_Z : 0) | (smooth ? ATTR_RGB : 0) |
         (textured ? ATTR_TEX : 0);
}

// Colors of a smooth primitive in the record format (see PartSmooth); false
// when a value or a gradient does not fit. `anchor`: the offset of a column
// on the screen from the reference column (see storePrimitive()). The 8.8
// gradients are rounded, by up to 1/512 a pixel, and the reference pixel of
// a primitive that reaches far beyond the screen may lie thousands of pixels
// away from it (a wall beside the camera), so the start value is chosen to
// make the plane exact at the anchor rather than at the reference pixel: the
// rounding then adds up over the screen's width at most.
static inline bool packSmooth(const PlaneSet &ps, int anchor, PartSmooth &out) {
  auto fits = [](int32_t v) { return v >= INT16_MIN && v <= INT16_MAX; };
  for (int k = 0; k < 3; k++) {
    const Plane &p = ps.p[A_R + k];
    const int32_t dx = (p.dx + (1 << 7)) >> 8;  // 8.16 -> 8.8
    const int32_t dy = (p.dy + (1 << 7)) >> 8;
    // 8.16 at the anchor, back to the reference pixel by the rounded
    // gradient, then 10.6 (the same as before for an anchor of 0). The
    // rounding error of the gradient (+-128) times the anchor (+-32767)
    // fits in 32 bits.
    const int32_t drift = (p.dx - dx * 256) * anchor;
    const int64_t c0 = ((int64_t)p.a0 + drift + (1 << 9)) >> 10;
    if (c0 < INT16_MIN || c0 > INT16_MAX || !fits(dx) || !fits(dy))
      return false;
    out.c0[k] = (int16_t)c0;
    out.dx[k] = (int16_t)dx;
    out.dy[k] = (int16_t)dy;
  }
  return true;
}

#if SHAPOGFX3D_COMPACT_Z || SHAPOGFX3D_COMPACT_TEX
// Gradients in 16 bits with a shift (compact records): the smallest shift
// (0..15) that brings a gradient of magnitude m into 16 bits, the gradient
// rounded at that shift, and the value at the reference pixel that makes the
// rounded plane exact at the anchor (see storePrimitive()), so that the
// rounding, at most 2^-16 of the larger gradient per pixel, adds up over the
// screen at most and not over the distance of a reference pixel far beyond
// it.
static inline int gradShift(uint32_t m) {
  if (m <= 32767u) return 0;
  int sh = 17 - __builtin_clz(m);  // m >> sh is below 2^15
  if (((m >> (sh - 1)) + 1) >> 1 > 32767u) sh++;  // rounded up to 2^15
  return sh < 15 ? sh : 15;
}
static inline uint32_t absU(int32_t v) {
  return v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
}
static inline int16_t gradRound(int32_t v, int sh) {
  // |v| <= GRAD_LIMIT: the rounding stays within 32 bits
  const int32_t q = sh ? ((v >> (sh - 1)) + 1) >> 1 : v;
  return (int16_t)(q < -32767 ? -32767 : (q > 32767 ? 32767 : q));
}
static inline int32_t anchoredValue(const Plane &p, int16_t dx, int sh,
                                    int anchor) {
  const uint32_t err = (uint32_t)p.dx - ((uint32_t)(int32_t)dx << sh);
  return (int32_t)((uint32_t)p.a0 + err * (uint32_t)anchor);
}
#endif

// The depth plane (8.24) in the record format. `anchor`: see
// storePrimitive().
static inline void packDepth(const Plane &p, int anchor, PartZ &out) {
  (void)anchor;
#if SHAPOGFX3D_DEPTH_BITS == 16
  auto clamp16 = [](int32_t v) {
    return (int16_t)(v < -32767 ? -32767 : (v > 32767 ? 32767 : v));
  };
  out.z0 = clamp16((p.a0 + (1 << 9)) >> 10);  // 8.24 -> 2.14
  // Gradients 8.24 -> 1.(15 + sh), sh as large as the 16 bits allow. At
  // most 14, so that a depth difference within the primitive (below 2^16 in
  // 1.15) times 2^sh stays within 32 bits in depthAt().
  auto scaled = [](int32_t v, int sh) -> int64_t {
    return sh < 9 ? ((int64_t)v + ((int64_t)1 << (8 - sh))) >> (9 - sh)
                  : (int64_t)v * ((int64_t)1 << (sh - 9));
  };
  int sh = 14;
  while (sh > 0 && (std::abs(scaled(p.dx, sh)) > 32767 ||
                    std::abs(scaled(p.dy, sh)) > 32767))
    sh--;
  const int64_t dx = scaled(p.dx, sh), dy = scaled(p.dy, sh);
  if (dx < -32767 || dx > 32767 || dy < -32767 || dy > 32767) {
    out.zdx = out.zdy = 0;  // steeper than 1 NDC per pixel: constant
    out.zsh = 0;
  } else {
    out.zdx = (int16_t)dx;
    out.zdy = (int16_t)dy;
    out.zsh = (uint8_t)sh;
  }
#elif SHAPOGFX3D_COMPACT_Z
  const int sh = gradShift(std::max(absU(p.dx), absU(p.dy)));
  out.zdx = gradRound(p.dx, sh);
  out.zdy = gradRound(p.dy, sh);
  // The low 4 bits (below 2^-20 NDC) carry the shift
  const uint32_t z0 = (uint32_t)anchoredValue(p, out.zdx, sh, anchor) + 8u;
  out.z0 = (int32_t)((z0 & ~15u) | (uint32_t)sh);
#else
  out.z = p;
#endif
}

#if SHAPOGFX3D_TEXTURE
// The texture planes in the record format. `anchor`: see storePrimitive().
// (always inline: left to itself, GCC stops inlining this per-triangle step
// when other functions of this file grow)
__attribute__((always_inline)) static inline void packTex(const PlaneSet &ps, int anchor, PartTex &out) {
  out.tex = ps.tex;
  out.log2s = ps.log2s;
#if SHAPOGFX3D_COMPACT_TEX
  out.log2wh = (uint8_t)(ps.log2w | (ps.log2h << 4));  // sizes below 2^16
  int sh[3] = {0, 0, 0};
  for (int k = 0; k < TEX_PLANES; k++) {
    const Plane &p = ps.p[A_T0 + k];
    sh[k] = gradShift(std::max(absU(p.dx), absU(p.dy)));
  }
  out.shUV = (uint8_t)(sh[0] | (sh[1] << 4));
  out.shW = (uint8_t)sh[2];
  for (int k = 0; k < TEX_PLANES; k++) {
    const Plane &p = ps.p[A_T0 + k];
    out.dx[k] = gradRound(p.dx, sh[k]);
    out.dy[k] = gradRound(p.dy, sh[k]);
    out.a0[k] = anchoredValue(p, out.dx[k], sh[k], anchor);
  }
#else
  (void)anchor;
  out.log2w = ps.log2w;
  out.log2h = ps.log2h;
  for (int k = 0; k < TEX_PLANES; k++) out.p[k] = ps.p[A_T0 + k];
#endif
}
#endif

// Write the record of a primitive whose header and planes are complete. A
// smooth primitive whose color gradients do not fit the record is stored
// flat, in the color of its first vertex.
void Graphics3D::storePrimitive(const TriHead &h, const PlaneSet &ps,
                                bool smooth, bool textured) {
  PartSmooth sm = {};
  // The anchor of the planes stored with rounded gradients: the reference
  // column, or the nearest column of the screen when it lies beyond (yMin is
  // a row of the screen already)
  const int anchor =
      std::max(0, std::min((int)screenW_ - 1, refColumn(h))) - refColumn(h);
  const bool flattened = smooth && !packSmooth(ps, anchor, sm);
  if (flattened) smooth = false;
  const bool depth = !(h.layer & LayerId::NO_DEPTH);
  uint8_t *rec = allocRecord(TRI_REC_SIZE[recIndex(depth, smooth, textured)]);
  if (!rec) {  // buffer overflow: drop for this frame
    triDropped_++;
    return;
  }
  makeRecord(rec, h, depth, smooth, textured, [&](auto &t) {
    using R = std::remove_reference_t<decltype(t)>;
    if (flattened) {
      t.flags |= TriFlags::FLAT;
      t.rasterFn |= 1;
    }
    if constexpr (R::HAS_DEPTH) packDepth(ps.p[A_Z], anchor, t);
    if constexpr (R::SMOOTH) {
      static_cast<PartSmooth &>(t) = sm;
    } else {
      t.r = ps.fr;
      t.g = ps.fg;
      t.b = ps.fb;
    }
    if constexpr (R::TEXTURED) packTex(ps, anchor, t);
  });
  triCount_++;
}

// The logarithms of a texture's sizes (see PartTex)
static inline void textureSizes(const Texture *tex, uint8_t &log2w,
                                uint8_t &log2h, uint8_t &log2s) {
  log2w = (uint8_t)gfx2d::log2Floor(tex->width);
  log2h = (uint8_t)gfx2d::log2Floor(tex->height);
  log2s = TEX_NO_INTERP;
  const uint32_t s = tex->stride;
  if (tex->width >= 2 && tex->height >= 2 && s >= 2 &&
      s <= (1u << FIX_SHIFT) && (s & (s - 1)) == 0) {
    log2s = (uint8_t)gfx2d::log2Floor((int)s);
  }
}

// Whether the triangles of a primitive with textures of format tf carry
// texture coordinates
static inline bool hasTexCoords(const PrimSetup &prim, TexFmt tf) {
#if SHAPOGFX3D_SHADER && SHAPOGFX3D_TEXTURE
  return tf != TexFmt::NONE || prim.uv;
#else
  (void)prim;
  return tf != TexFmt::NONE;
#endif
}

// The part of PrimSetup that goes into the headers of its triangles
static void setupHeaders(PrimSetup &prim) {
  const Material *mat = prim.mat;
  const TexFmt tf = texFmtOf(prim.tex);
  prim.textured = hasTexCoords(prim, tf);
  uint8_t flags = prim.textured ? TriFlags::TEX : 0;
#if SHAPOGFX3D_BLEND
  // A texture with alpha makes the triangle translucent even in BlendMode::NONE
  const bool texAlpha = texFmtHasAlpha(tf);
  int blend = (int)mat->blendMode;
  if (texAlpha && mat->blendMode == BlendMode::NONE)
    blend = (int)BlendMode::ALPHA;
  if (mat->blendMode == BlendMode::NONE && !texAlpha) flags |= TriFlags::OPAQUE;
#else
  const int blend = (int)BlendMode::NONE;
  flags |= TriFlags::OPAQUE;  // translucency compiled out
#endif
  const int fn = (int)tf * RASTER_PER_TEX + blend * 2;
  prim.flags[0] = flags | TriFlags::FLAT;
  prim.flags[1] = flags;
  prim.rasterFn[0] = (uint8_t)(fn + 1);
  prim.rasterFn[1] = (uint8_t)fn;
  prim.alpha64 = materialAlpha64(mat);
  prim.log2w = prim.log2h = 0;
  prim.log2s = TEX_NO_INTERP;
  if (prim.tex) textureSizes(prim.tex, prim.log2w, prim.log2h, prim.log2s);
}

// Header fields of a triangle other than its geometry, sort key and layer,
// and the texture of its planes. `smooth`: the vertex colors differ.
static inline void triangleHeader(TriHead &h, PlaneSet &ps,
                                  const PrimSetup &prim, bool smooth) {
  h.flags = prim.flags[smooth];
  h.rasterFn = prim.rasterFn[smooth];
  h.alpha64 = prim.alpha64;
#if SHAPOGFX3D_SHADER
  h.shader = prim.shader;
#endif
  ps.tex = prim.tex;
  ps.log2w = prim.log2w;
  ps.log2h = prim.log2h;
  ps.log2s = prim.log2s;
}

#if SHAPOGFX3D_UNLIT
static inline uint8_t unlitRasterFn(const Material *mat, bool flat) {
#if SHAPOGFX3D_BLEND
  const int blend = (int)mat->blendMode;
#else
  (void)mat;
  const int blend = (int)BlendMode::NONE;
#endif
  return (uint8_t)((int)TexFmt::NONE * RASTER_PER_TEX + blend * 2 +
                   (flat ? 1 : 0));
}

// OPAQUE unless the material really blends
static inline uint8_t opaqueFlag(const Material *mat) {
#if SHAPOGFX3D_BLEND
  return (mat->blendMode == BlendMode::NONE) ? TriFlags::OPAQUE : 0;
#else
  (void)mat;
  return TriFlags::OPAQUE;
#endif
}
#endif

// Reference column of the planes, from an x (16.16) on the primitive in row
// yMin
static inline int16_t referenceColumn(int32_t x) {
  return (int16_t)(x >> FP_SHIFT);
}

// x (16.16) at the center of `row` of the edge with upper end (xs, ys) and
// slope s. For whole rows k, edgeX(row) + s * k == edgeX(row + k) exactly, so
// two triangles sharing an edge compute the same x on every row whatever row
// each starts it from, and no pixel center falls between them.
static inline int32_t edgeX(int32_t xs, int32_t ys, int32_t s, int row) {
  const int64_t oy = (((int64_t)row << FP_SHIFT) + FP_HALF) - ys;
  return clampFix(xs + (mulFit(s, oy) >> FP_SHIFT), SCREEN_MAX);
}

// Rows, edges and reference column of a triangle whose vertices (16.16 px,
// within the guard band) are sorted by y, given the slopes of its edges
// top->middle, middle->bottom and top->bottom (16.16 px per row, 0 where
// horizontal). False when it covers no pixel row of the screen.
__attribute__((noinline)) static bool triangleGeometry(const int32_t *x,
                                                       const int32_t *y,
                                                       const int32_t *slopes,
                                                       int screenH,
                                                       TriHead &h) {
  // Rows whose centers the triangle covers: ceil(y - 0.5) .. floor(y - 0.5)
  auto ceilRow = [](int32_t v) -> int {
    return (v - FP_HALF + 0xFFFF) >> FP_SHIFT;
  };
  const int yMin = std::max(ceilRow(y[0]), 0);
  const int yMax = std::min((int)((y[2] - FP_HALF) >> FP_SHIFT), screenH - 1);
  if (yMin > yMax) return false;
  const int yMid = std::max(yMin, std::min(yMax + 1, ceilRow(y[1])));
  h.yMin = (coord_t)yMin;
  h.yMax = (coord_t)yMax;
  h.yMid = (coord_t)yMid;

#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  // The slopes rounded to 16 significant bits first, and the edges from
  // those. An edge depends on its end points only and starts on the same
  // row in every triangle that has it (the row of its upper end, or row 0
  // above the screen), so the rounding leaves no gap between two triangles.
  TriHead &g = h;
  int32_t sl[3];
  int ex[3];
  for (int k = 0; k < 3; k++) {
    ex[k] = slopeExponent(slopes[k]);
    g.gm[k] = slopeMantissa(slopes[k], ex[k]);
    sl[k] = (int32_t)((uint32_t)(int32_t)g.gm[k] << ex[k]);
  }
  const int32_t ex0 = edgeX(x[0], y[0], sl[0], yMin);
  const int32_t ex1 = edgeX(x[1], y[1], sl[1], yMid);
  const int32_t ex2 = edgeX(x[0], y[0], sl[2], yMin);
  // The exponents take the 5 low bits; the column (x >> 16) is unchanged
  g.gw[0] = (int32_t)(((uint32_t)ex0 & ~31u) | (uint32_t)ex[0]);
  g.gw[1] = (int32_t)(((uint32_t)ex1 & ~31u) | (uint32_t)ex[1]);
  g.gw[2] = (int32_t)(((uint32_t)ex2 & ~31u) | (uint32_t)ex[2]);
  const int32_t longSlope = sl[2];
#else
  TriGeo &g = h.geo.tri;
  for (int k = 0; k < 3; k++) g.slope[k] = slopes[k];
  g.x[0] = edgeX(x[0], y[0], g.slope[0], yMin);
  g.x[1] = edgeX(x[1], y[1], g.slope[1], yMid);
  g.x[2] = edgeX(x[0], y[0], g.slope[2], yMin);
  h.xa = referenceColumn(g.x[2]);
  const int32_t longSlope = g.slope[2];
#endif
  // The long edge is on the left when the middle vertex lies to its right
  if (x[0] + (mulFit(longSlope, (int64_t)y[1] - y[0]) >> FP_SHIFT) < x[1]) {
    h.flags |= TriFlags::LEFT_LONG;
  }
  return true;
}

// What the setup of every triangle around a projected vertex needs, computed
// once per vertex. Not in the vertex stage: a mesh of flat faces, which share
// vertices only within a face, would pay for those facing away as well.
#if SHAPOGFX3D_FIXED_POINT
static inline void finishVertex(const CachedVertex &v, int screenW, int screenH,
                                float) {
  const int32_t x = v.sv.sx.raw, y = v.sv.sy.raw;
  // (project() has clamped the position to the guard band)
  v.outside = (uint8_t)((x < 0 ? Outside::LEFT : 0) |
                        (x > screenW << FP_SHIFT ? Outside::RIGHT : 0) |
                        (y < 0 ? Outside::ABOVE : 0) |
                        (y > screenH << FP_SHIFT ? Outside::BELOW : 0));
}
#else
// Guard band of the float setup in pixels, a little inside the record limit
static constexpr float GUARD = (float)(SCREEN_MAX >> FP_SHIFT) - 2.0f;

static inline void finishVertex(const CachedVertex &v, int screenW, int screenH,
                                float depthBias) {
  const float x = v.sv.sx, y = v.sv.sy;
  const bool inside = std::fabs(x) <= GUARD && std::fabs(y) <= GUARD;
  v.outside = (uint8_t)((x < 0.0f ? Outside::LEFT : 0) |
                        (x > (float)screenW ? Outside::RIGHT : 0) |
                        (y < 0.0f ? Outside::ABOVE : 0) |
                        (y > (float)screenH ? Outside::BELOW : 0) |
                        (inside ? 0 : Outside::GUARD_BAND));
  v.x = fixF(x, FIX_ONE, SCREEN_MAX);
  v.y = fixF(y, FIX_ONE, SCREEN_MAX);
  v.attrZ = clampf(v.sv.z + depthBias, -120.0f, 120.0f) * Z_ONE;
}
#endif

// The three vertices finished, and the sides of the screen they all lie beyond
// (in the low bits) with whether any is outside the guard band
static inline uint8_t outsideOf(const CachedVertex &a, const CachedVertex &b,
                                const CachedVertex &c, int screenW,
                                int screenH, float depthBias) {
  if ((a.outside | b.outside | c.outside) & Outside::UNKNOWN) {
    for (const CachedVertex *v : {&a, &b, &c}) {
      if (v->outside & Outside::UNKNOWN)
        finishVertex(*v, screenW, screenH, depthBias);
    }
  }
  return (uint8_t)((a.outside & b.outside & c.outside & Outside::SCREEN) |
                   ((a.outside | b.outside | c.outside) & Outside::GUARD_BAND));
}

#if !SHAPOGFX3D_FIXED_POINT

namespace detail {
// A vertex of the float setup: screen position in pixels and in 16.16, and
// the attributes that are linear in screen space, in the record formats (A_*).
// Only those the triangle needs are set, except for clipping.
struct SetupVertex {
  float x, y;
  int32_t fx, fy;
  float a[A_COUNT];
};
}  // namespace detail

// Planes through the attributes of three setup vertices, evaluated at the
// reference pixel
struct PlaneSolver {
  float x10, y10, x20, y20, invDet;
  float rx, ry;  // center of the reference pixel minus vertex 0
  Plane operator()(float a0, float a1, float a2) const {
    const float d1 = a1 - a0, d2 = a2 - a0;
    const float dx = (d1 * y20 - d2 * y10) * invDet;
    const float dy = (d2 * x10 - d1 * x20) * invDet;
    constexpr float LIM = (float)GRAD_LIMIT;
    if (!(std::fabs(dx) < LIM) || !(std::fabs(dy) < LIM)) {
      return {fixF((a0 + a1 + a2) * (1.0f / 3.0f), 1.0f, INT32_MAX), 0, 0};
    }
    return {fixF(a0 + dx * rx + dy * ry, 1.0f, INT32_MAX),
            fixF(dx, 1.0f, GRAD_LIMIT), fixF(dy, 1.0f, GRAD_LIMIT)};
  }
};

// Geometry and planes of the triangle p0 p1 p2 (any order; within the guard
// band). False when it covers no pixel row of the screen.
__attribute__((noinline)) static bool setupTriangle(const SetupVertex *p0,
                                                    const SetupVertex *p1,
                                                    const SetupVertex *p2,
                                                    int screenH, uint32_t attrs,
                                                    TriHead &h, PlaneSet &ps) {
  if (p1->y < p0->y) std::swap(p0, p1);
  if (p2->y < p1->y) std::swap(p1, p2);
  if (p1->y < p0->y) std::swap(p0, p1);
  const float x10 = p1->x - p0->x, y10 = p1->y - p0->y;
  const float x20 = p2->x - p0->x, y20 = p2->y - p0->y;
  const float det = x10 * y20 - x20 * y10;
  if (!(det != 0.0f)) return false;  // a sliver left by clipping
  const int32_t x[3] = {p0->fx, p1->fx, p2->fx};
  const int32_t y[3] = {p0->fy, p1->fy, p2->fy};
  auto slope = [](const SetupVertex *a, const SetupVertex *b) {
    return b->y > a->y ? fixF((b->x - a->x) / (b->y - a->y), FIX_ONE, SLOPE_MAX)
                       : 0;
  };
  const int32_t slopes[3] = {slope(p0, p1), slope(p1, p2), slope(p0, p2)};
  if (!triangleGeometry(x, y, slopes, screenH, h)) return false;

  const PlaneSolver solve = {x10,
                             y10,
                             x20,
                             y20,
                             1.0f / det,
                             (float)refColumn(h) + 0.5f - p0->x,
                             (float)h.yMin + 0.5f - p0->y};
  for (int k = 0; k < A_COUNT; k++) {
    if (attrs & (1u << k)) ps.p[k] = solve(p0->a[k], p1->a[k], p2->a[k]);
  }
  return true;
}

// A vertex of a triangle clipped to the guard band: its position and its
// weights of the triangle's vertices 1 and 2 (the attributes follow from
// them, being linear in screen space)
struct ClipVertex {
  float x, y, w1, w2;
};

// Clip the polygon `in` (n vertices) against the half plane where
// sign * (coordinate `axis`) <= lim; returns the vertex count of `out`
static int clipPolygon(const ClipVertex *in, int n, ClipVertex *out, int axis,
                       float sign, float lim) {
  auto coord = [&](const ClipVertex &v) {
    return sign * (axis ? v.y : v.x) - lim;
  };
  int m = 0;
  for (int i = 0; i < n; i++) {
    const ClipVertex &a = in[i], &b = in[(i + 1) % n];
    const float da = coord(a), db = coord(b);
    if (da <= 0.0f) out[m++] = a;
    if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
      const float t = da / (da - db);
      out[m++] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                  a.w1 + (b.w1 - a.w1) * t, a.w2 + (b.w2 - a.w2) * t};
    }
  }
  return m;
}

void Graphics3D::emitTriangle(const CachedVertex &a, const CachedVertex &b,
                              const CachedVertex &c, const PrimSetup &prim) {
  if (!a.ok || !b.ok || !c.ok) return;

  // Back-face culling (screen y points down, so front-facing = negative area)
  const float area2 = (b.sv.sx - a.sv.sx) * (c.sv.sy - a.sv.sy) -
                      (c.sv.sx - a.sv.sx) * (b.sv.sy - a.sv.sy);
  if (area2 == 0.0f) return;
  if (area2 > 0.0f && !(prim.mat->flags & MaterialFlags::DOUBLE_SIDED)) return;

  // Wholly beside, above or below the screen: no record. triangleGeometry()
  // drops what covers no row of it, but a triangle beside it would be stored
  // and walked for spans that are all empty
  const uint8_t outside = outsideOf(a, b, c, screenW_, screenH_, depthBias_);
  if (outside & Outside::SCREEN) return;

  // A vertex beyond the guard band takes the clipping variant
  if (!(outside & Outside::GUARD_BAND)) {
    emitTriangleSetup<false>(a, b, c, prim);
  } else {
    emitTriangleSetup<true>(a, b, c, prim);
  }
}

// The setup of a triangle that passed culling. Two out-of-line variants, so
// that the clip buffers of the rare CLIP one take stack only when used and
// never on top of the other's frame.
template <bool CLIP>
__attribute__((noinline)) void Graphics3D::emitTriangleSetup(
    const CachedVertex &a, const CachedVertex &b, const CachedVertex &c,
    const PrimSetup &prim) {
  // Interpolated color only where the three vertex colors differ; the record
  // of a flat triangle holds one color instead of three planes
#if SHAPOGFX3D_GOURAUD
  const bool smooth =
      !(a.sv.r == b.sv.r && a.sv.r == c.sv.r && a.sv.g == b.sv.g &&
        a.sv.g == c.sv.g && a.sv.b == b.sv.b && a.sv.b == c.sv.b);
#else
  const bool smooth = false;  // flat shading: the first vertex as passed in
#endif
  [[maybe_unused]] const Texture *const tex = prim.tex;
  const bool textured = prim.textured;

  TriHead h;
  PlaneSet ps;
  triangleHeader(h, ps, prim, smooth);
  h.sortKey = sortKeyOf((a.viewZ + b.viewZ + c.viewZ) * (1.0f / 3.0f));
  h.layer = layerByte();
  const bool depth = !(h.layer & LayerId::NO_DEPTH);

  // Flat: the color of the first vertex as passed in
  ps.fr = color8(a.sv.r);
  ps.fg = color8(a.sv.g);
  ps.fb = color8(a.sv.b);

  const CachedVertex *cv[3] = {&a, &b, &c};
  SetupVertex sv[3];
  for (int i = 0; i < 3; i++) {
    const ShadedVertex &v = cv[i]->sv;
    sv[i].x = v.sx;
    sv[i].y = v.sy;
    sv[i].fx = cv[i]->x;
    sv[i].fy = cv[i]->y;
    sv[i].a[A_Z] = cv[i]->attrZ;
    if (CLIP || smooth) {
      sv[i].a[A_R] = v.r * FIX_ONE;
      sv[i].a[A_G] = v.g * FIX_ONE;
      sv[i].a[A_B] = v.b * FIX_ONE;
    }
    if (CLIP) {  // (which interpolates all of them)
      for (int k = A_T0; k < A_COUNT; k++) sv[i].a[k] = 0.0f;
    }
  }
#if SHAPOGFX3D_TEXTURE
  if (textured) {
    // Wrap texture coordinates per triangle to keep them small (subtract the
    // texture period below the minimum from all three vertices; relative
    // values are unchanged). Sizes are powers of two.
    float u[3], v[3];
    for (int i = 0; i < 3; i++) {
      u[i] = clampf(cv[i]->sv.u, -30000.0f, 30000.0f);
      v[i] = clampf(cv[i]->sv.v, -30000.0f, 30000.0f);
    }
    const int wPot = 1 << ps.log2w;
    const int hPot = 1 << ps.log2h;
    const float uOff =
        (float)(floorCoord(std::min({u[0], u[1], u[2]})) & ~(wPot - 1));
    const float vOff =
        (float)(floorCoord(std::min({v[0], v[1], v[2]})) & ~(hPot - 1));
    if (!SHAPOGFX3D_SHADER || tex) {  // (a shader's own values stay as they are)
      for (int i = 0; i < 3; i++) {
        u[i] = clampf(u[i] - uOff, 0.0f, 30000.0f);
        v[i] = clampf(v[i] - vOff, 0.0f, 30000.0f);
      }
    }
#if SHAPOGFX3D_PERSPECTIVE >= 1
    // (u/w, v/w, 1/w) are linear in screen space. 1/w is scaled so that its
    // largest vertex value lies in [2^IW_NORM, 2^(IW_NORM + 1)).
    const int k = IW_NORM - floatExponent(std::max({a.sv.invW, b.sv.invW, c.sv.invW}));
    const float scale = pow2f(k / 2) * pow2f(k - k / 2);
    for (int i = 0; i < 3; i++) {
      const float iw = cv[i]->sv.invW * scale;
      sv[i].a[A_T0] = u[i] * iw * (FIX_ONE / (float)(1u << UW_SHIFT));
      sv[i].a[A_T1] = v[i] * iw * (FIX_ONE / (float)(1u << UW_SHIFT));
      sv[i].a[A_T2] = iw;
    }
#else
    for (int i = 0; i < 3; i++) {
      sv[i].a[A_T0] = u[i] * FIX_ONE;
      sv[i].a[A_T1] = v[i] * FIX_ONE;
    }
#endif
  }
#endif  // SHAPOGFX3D_TEXTURE

  const uint32_t attrs = attrMask(depth, smooth, textured);
  if constexpr (!CLIP) {
    if (setupTriangle(&sv[0], &sv[1], &sv[2], screenH_, attrs, h, ps)) {
      storePrimitive(h, ps, smooth, textured);
    }
  } else {
    // Clip to the guard band in screen space, where every stored attribute
    // is linear, and store the pieces
    // 3 vertices + one per clip plane; the fan's setup vertices reuse the
    // second buffer once the clipping is done
    ClipVertex bufA[7];
    union {
      ClipVertex bufB[7];
      SetupVertex p[3];
    } u;
    ClipVertex *const bufB = u.bufB;
    bufA[0] = {sv[0].x, sv[0].y, 0.0f, 0.0f};
    bufA[1] = {sv[1].x, sv[1].y, 1.0f, 0.0f};
    bufA[2] = {sv[2].x, sv[2].y, 0.0f, 1.0f};
    int n = 3;
    n = clipPolygon(bufA, n, bufB, 0, 1.0f, GUARD);
    n = clipPolygon(bufB, n, bufA, 0, -1.0f, GUARD);
    n = clipPolygon(bufA, n, bufB, 1, 1.0f, GUARD);
    n = clipPolygon(bufB, n, bufA, 1, -1.0f, GUARD);
    // Fan triangles, their attributes from the weights
    auto vertexAt = [&](const ClipVertex &cv, SetupVertex &out) {
      out.x = cv.x;
      out.y = cv.y;
      out.fx = fixF(cv.x, FIX_ONE, SCREEN_MAX);
      out.fy = fixF(cv.y, FIX_ONE, SCREEN_MAX);
      for (int k = 0; k < A_COUNT; k++) {
        out.a[k] = sv[0].a[k] + (sv[1].a[k] - sv[0].a[k]) * cv.w1 +
                   (sv[2].a[k] - sv[0].a[k]) * cv.w2;
      }
    };
    SetupVertex *const p = u.p;
    vertexAt(bufA[0], p[0]);
    const uint8_t flags = h.flags;  // setupTriangle() adds geometry flags
    for (int i = 1; i + 1 < n; i++) {
      vertexAt(bufA[i], p[1]);
      vertexAt(bufA[i + 1], p[2]);
      h.flags = flags;
      if (setupTriangle(&p[0], &p[1], &p[2], screenH_, attrs, h, ps)) {
        storePrimitive(h, ps, smooth, textured);
      }
    }
  }
}

#else  // SHAPOGFX3D_FIXED_POINT

namespace detail {
// A vertex of the fixed-point setup: screen position (16.16 px) and the
// attributes in the record formats (A_*)
struct SetupVertex {
  int32_t x, y;
  int32_t a[A_COUNT];
};
}  // namespace detail

// Cramer's rule works on 14.14 px, so that the products of the guard band's
// coordinate differences and the attribute differences fit 64 bits
static constexpr int CR_DROP = 2;

// Planes through the attributes of three setup vertices, evaluated at the
// reference pixel
struct PlaneSolver {
  int32_t x10, y10, x20, y20;  // 14.14 px (fit 32 bits for any COORD_BITS)
  Rcp rd;                      // 1 / det
  int64_t rx, ry;  // center of the reference pixel minus vertex 0, 16.16 px
  __attribute__((noinline)) Plane operator()(int32_t a0, int32_t a1,
                                             int32_t a2) const {
    const int64_t d1 = (int64_t)a1 - a0, d2 = (int64_t)a2 - a0;
    const int32_t dx = mulRcp(mulFit(d1, y20) - mulFit(d2, y10), rd,
                              FP_SHIFT - CR_DROP, GRAD_LIMIT);
    const int32_t dy = mulRcp(mulFit(d2, x10) - mulFit(d1, x20), rd,
                              FP_SHIFT - CR_DROP, GRAD_LIMIT);
    if (dx == GRAD_LIMIT || dx == -GRAD_LIMIT || dy == GRAD_LIMIT ||
        dy == -GRAD_LIMIT) {
      return {a0 / 3 + a1 / 3 + a2 / 3, 0, 0};
    }
    return {clampFix(a0 + ((mulFit(dx, rx) + mulFit(dy, ry)) >> FP_SHIFT),
                     INT32_MAX),
            dx, dy};
  }
};

// The coordinate differences and the reciprocal of the determinant of a
// triangle sorted by y; false when it is degenerate. The steps of the
// fixed-point setup are separate functions, which keeps their 64-bit
// temporaries out of each other's stack frames (on a Cortex-M0+ an inlined
// chain of them costs hundreds of bytes of stack).
__attribute__((noinline)) static bool makeSolver(const int32_t *x,
                                                 const int32_t *y,
                                                 PlaneSolver &s) {
  s.x10 = (int32_t)(((int64_t)x[1] - x[0]) >> CR_DROP);
  s.y10 = (int32_t)(((int64_t)y[1] - y[0]) >> CR_DROP);
  s.x20 = (int32_t)(((int64_t)x[2] - x[0]) >> CR_DROP);
  s.y20 = (int32_t)(((int64_t)y[2] - y[0]) >> CR_DROP);
  const int64_t det = arch::mul64(s.x10, s.y20) - arch::mul64(s.x20, s.y10);
  if (det == 0) return false;
  s.rd = makeRcp(det);
  return true;
}

// Slopes of the edges top->middle, middle->bottom and top->bottom
__attribute__((noinline)) static void edgeSlopes(const int32_t *x,
                                                 const int32_t *y,
                                                 int32_t *slopes) {
  static const uint8_t EDGE[3][2] = {{0, 1}, {1, 2}, {0, 2}};
  for (int k = 0; k < 3; k++) {
    const int i = EDGE[k][0], j = EDGE[k][1];
    slopes[k] = y[j] > y[i] ? divQ((int64_t)x[j] - x[i], (int64_t)y[j] - y[i],
                                   FP_SHIFT, SLOPE_MAX)
                            : 0;
  }
}

// Geometry and planes of the triangle p0 p1 p2 (any order). False when it
// covers no pixel row of the screen.
__attribute__((noinline)) static bool setupTriangle(const SetupVertex *p0,
                                                    const SetupVertex *p1,
                                                    const SetupVertex *p2,
                                                    int screenH, uint32_t attrs,
                                                    TriHead &h, PlaneSet &ps) {
  if (p1->y < p0->y) std::swap(p0, p1);
  if (p2->y < p1->y) std::swap(p1, p2);
  if (p1->y < p0->y) std::swap(p0, p1);
  const int32_t x[3] = {p0->x, p1->x, p2->x}, y[3] = {p0->y, p1->y, p2->y};
  PlaneSolver solve;
  if (!makeSolver(x, y, solve)) return false;
  int32_t slopes[3];
  edgeSlopes(x, y, slopes);
  if (!triangleGeometry(x, y, slopes, screenH, h)) return false;
  solve.rx = ((int64_t)refColumn(h) * (1 << FP_SHIFT) + FP_HALF) - x[0];
  solve.ry = (((int64_t)h.yMin << FP_SHIFT) + FP_HALF) - y[0];
  for (int k = 0; k < A_COUNT; k++) {
    if (attrs & (1u << k)) ps.p[k] = solve(p0->a[k], p1->a[k], p2->a[k]);
  }
  return true;
}

void Graphics3D::emitTriangle(const CachedVertex &a, const CachedVertex &b,
                              const CachedVertex &c, const PrimSetup &prim) {
  if (!a.ok || !b.ok || !c.ok) return;

  // Back-face culling (screen y points down, so front-facing = negative area)
  // (in the 14.14 px of the setup, whose differences fit 32 bits for any
  // SHAPOGFX_COORD_BITS)
  auto d = [](screen_t p, screen_t q) {
    return ((int64_t)p.raw - q.raw) >> CR_DROP;
  };
  const int64_t area2 = mulFit(d(b.sv.sx, a.sv.sx), d(c.sv.sy, a.sv.sy)) -
                        mulFit(d(c.sv.sx, a.sv.sx), d(b.sv.sy, a.sv.sy));
  if (area2 == 0) return;
  if (area2 > 0 && !(prim.mat->flags & MaterialFlags::DOUBLE_SIDED)) return;

  // Wholly beside, above or below the screen: no record (see the float build)
  if (outsideOf(a, b, c, screenW_, screenH_, depthBias_)) return;

    // Interpolated color only where the three vertex colors differ; the record
    // of a flat triangle holds one color instead of three planes
#if SHAPOGFX3D_GOURAUD
  const bool smooth =
      !(a.sv.r == b.sv.r && a.sv.r == c.sv.r && a.sv.g == b.sv.g &&
        a.sv.g == c.sv.g && a.sv.b == b.sv.b && a.sv.b == c.sv.b);
#else
  const bool smooth = false;  // flat shading: the first vertex as passed in
#endif
  [[maybe_unused]] const Texture *const tex = prim.tex;
  const bool textured = prim.textured;

  TriHead h;
  PlaneSet ps;
  triangleHeader(h, ps, prim, smooth);
  // The average in 32 bits (a 64-bit division is a slow library call on a
  // core without an FPU): a quarter of the sum, divided by 3, times 4
  h.sortKey =
      sortKeyOf(((a.viewZ.raw >> 2) + (b.viewZ.raw >> 2) + (c.viewZ.raw >> 2)) /
                3 * 4);
  h.layer = layerByte();
  const bool depth = !(h.layer & LayerId::NO_DEPTH);

  // Flat: the color of the first vertex as passed in
  ps.fr = color8(a.sv.r);
  ps.fg = color8(a.sv.g);
  ps.fb = color8(a.sv.b);

  // The vertices in the formats of the record, as plain integers from here
  const CachedVertex *cv[3] = {&a, &b, &c};
  SetupVertex sv[3];
  for (int i = 0; i < 3; i++) {
    const ShadedVertex &v = cv[i]->sv;
    sv[i].x = v.sx.raw;
    sv[i].y = v.sy.raw;
    sv[i].a[A_Z] = clampFix((int64_t)v.z.raw + prim.depthBias, Z_MAX_FP);
    sv[i].a[A_R] = v.r.raw << 8;  // 8.8 -> 8.16
    sv[i].a[A_G] = v.g.raw << 8;
    sv[i].a[A_B] = v.b.raw << 8;
    for (int k = A_T0; k < A_COUNT; k++) sv[i].a[k] = 0;
  }
#if SHAPOGFX3D_TEXTURE
  if (textured) {
    int32_t u[3], v[3];
    for (int i = 0; i < 3; i++) {
      u[i] = cv[i]->sv.u.raw;
      v[i] = cv[i]->sv.v.raw;
    }
    // Wrap texture coordinates per triangle to keep them small (subtract the
    // texture period below the minimum from all three vertices; relative
    // values are unchanged). Sizes are powers of two.
    const int wPot = 1 << ps.log2w;
    const int hPot = 1 << ps.log2h;
    const int32_t uOff =
        (std::min({u[0], u[1], u[2]}) >> FP_SHIFT) & ~(wPot - 1);
    const int32_t vOff =
        (std::min({v[0], v[1], v[2]}) >> FP_SHIFT) & ~(hPot - 1);
    if (!SHAPOGFX3D_SHADER || tex) {  // (a shader's own values stay as they are)
      for (int i = 0; i < 3; i++) {
        u[i] = clampFix((int64_t)u[i] - (int64_t)uOff * (1 << FP_SHIFT),
                        TEX_MAX_FP);
        v[i] = clampFix((int64_t)v[i] - (int64_t)vOff * (1 << FP_SHIFT),
                        TEX_MAX_FP);
      }
    }
#if SHAPOGFX3D_PERSPECTIVE >= 1
    // (u/w, v/w, 1/w) are linear in screen space. 1/w (Q26, positive) is
    // scaled so that its largest vertex value lies in [2^IW_NORM,
    // 2^(IW_NORM + 1)).
    const int32_t iwMax = std::max(
        {a.sv.invW.raw, b.sv.invW.raw, c.sv.invW.raw, (int32_t)1});
    const int sh = __builtin_clz((uint32_t)iwMax) - (31 - IW_NORM);
    for (int i = 0; i < 3; i++) {
      const int32_t iwRaw = cv[i]->sv.invW.raw;
      const int32_t iw = sh >= 0 ? iwRaw << sh : iwRaw >> -sh;
      sv[i].a[A_T0] = (int32_t)(arch::mul64(u[i], iw) >> UW_SHIFT);
      sv[i].a[A_T1] = (int32_t)(arch::mul64(v[i], iw) >> UW_SHIFT);
      sv[i].a[A_T2] = iw;
    }
#else
    for (int i = 0; i < 3; i++) {
      sv[i].a[A_T0] = u[i];
      sv[i].a[A_T1] = v[i];
    }
#endif
  }
#endif  // SHAPOGFX3D_TEXTURE

  // The vertex stage has clamped the screen coordinates to the guard band
  if (setupTriangle(&sv[0], &sv[1], &sv[2], screenH_,
                    attrMask(depth, smooth, textured), h, ps)) {
    storePrimitive(h, ps, smooth, textured);
  }
}

#endif  // SHAPOGFX3D_FIXED_POINT

// ---------------------------------------------------------------------------
// Points and lines
//
// They are unlit (diffuse x vertex color), never culled and clipped against
// the near plane. Both are stored in the triangle buffer and become spans in
// makeSpan(), so they are depth-resolved against everything else.

#if SHAPOGFX3D_UNLIT

// Header of a line or point other than its geometry
static inline void unlitHeader(TriHead &h, const Material *mat, uint8_t kind,
                               bool smooth) {
  h.flags = (uint8_t)(kind | opaqueFlag(mat) | (smooth ? 0 : TriFlags::FLAT));
  h.alpha64 = materialAlpha64(mat);
  h.rasterFn = unlitRasterFn(mat, !smooth);
#if SHAPOGFX3D_SHADER
  h.shader = 0;  // points and lines have none
#endif
}

#if SHAPOGFX3D_LINES
// The line setup drops two fraction bits where a coordinate difference
// multiplies another, so that the product fits 64 bits
static constexpr int LINE_DROP = 2;

// End point of a line in the setup: 16.16 px and the attributes in the
// record formats (depth, color)
struct LineEnd {
  int32_t x, y;
  int32_t a[A_B + 1];
};

// Geometry and planes of the segment p -> q (end points within the guard
// band). False when it misses the screen.
__attribute__((noinline)) static bool setupLine(const LineEnd &e0,
                                                const LineEnd &e1, int screenW,
                                                int screenH, uint32_t attrs,
                                                TriHead &h, PlaneSet &ps) {
  const bool swap = e1.y < e0.y;
  const LineEnd &p = swap ? e1 : e0, &q = swap ? e0 : e1;
  // Rows containing the end points; nothing to do when fully off screen
  const int yMin = std::max((int)(p.y >> FP_SHIFT), 0);
  const int yMax = std::min((int)(q.y >> FP_SHIFT), screenH - 1);
  if (yMin > yMax) return false;
  if (std::max(p.x, q.x) < 0 || std::min(p.x, q.x) >= (screenW << FP_SHIFT))
    return false;
  h.yMin = (coord_t)yMin;
  h.yMax = (coord_t)yMax;
  h.yMid = h.yMin;

  const int64_t dx = (int64_t)q.x - p.x, dy = (int64_t)q.y - p.y;  // dy >= 0
  const bool steep = dy >= (dx < 0 ? -dx : dx);
  if (steep) h.flags |= TriFlags::STEEP;
  const int32_t dxdy = dy > 0 ? divQ(dx, dy, FP_SHIFT, SLOPE_MAX) : 0;
  // x of the line at y (16.16), exactly from the end points
  auto xAt = [&](int64_t y) -> int32_t {
    if (dy <= 0) return p.x;
    return clampFix(p.x + (int64_t)divQ(dx * ((y - p.y) >> LINE_DROP),
                                        dy >> LINE_DROP, 0, INT32_MAX),
                    SCREEN_MAX);
  };
  // Reference pixel: on the segment, in row yMin
  const int64_t yRef = ((int64_t)yMin << FP_SHIFT) + FP_HALF;
  const int xa =
      referenceColumn(xAt(yRef < p.y ? p.y : (yRef > q.y ? q.y : yRef)));
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  const int e = slopeExponent(dxdy);
  h.gm[0] = slopeMantissa(dxdy, e);
  h.gw[0] = (int32_t)(((uint32_t)p.x & ~31u) | (uint32_t)e);
  h.gw[1] = q.x;
  h.gm[1] = (int16_t)(p.y >> FP_SHIFT);
  h.gm[2] = (int16_t)(q.y >> FP_SHIFT);
  h.gw[2] = (int32_t)(((uint32_t)xa << 16) | (((uint32_t)q.y >> 8) & 0xFF) << 8 |
                     (((uint32_t)p.y >> 8) & 0xFF));
#else
  LineGeo &g = h.geo.line;
  g.ax = p.x;
  g.ay = p.y;
  g.bx = q.x;
  g.by = q.y;
  g.dxdy = dxdy;
  const int64_t r0 = p.y >> FP_SHIFT;  // floor(ay)
  g.xRef = steep ? xAt(r0 * (1 << FP_SHIFT) + FP_HALF)
                 : xAt((r0 + 1) * (1 << FP_SHIFT));
  h.xa = (int16_t)xa;
#endif
  const int64_t ox = ((int64_t)xa * (1 << FP_SHIFT) + FP_HALF) - p.x;
  const int64_t oy = yRef - p.y;

  // Attributes vary along the major axis: per row for steep lines, per
  // column for shallow ones (see makeLineSpan)
  for (int k = 0; k <= A_B; k++) {
    if (!(attrs & (1u << k))) continue;
    const int64_t d = (int64_t)q.a[k] - p.a[k];
    const int64_t len = steep ? dy : dx;
    const int32_t grad =
        len != 0 ? divQ(d, len, FP_SHIFT, GRAD_LIMIT) : 0;  // per pixel
    if (grad == GRAD_LIMIT || grad == -GRAD_LIMIT) {
      ps.p[k] = {(int32_t)(((int64_t)p.a[k] + q.a[k]) / 2), 0, 0};
      continue;
    }
    const int32_t a0 = clampFix(
        p.a[k] + (mulFit(grad, steep ? oy : ox) >> FP_SHIFT), INT32_MAX);
    ps.p[k] = steep ? Plane{a0, 0, grad} : Plane{a0, grad, 0};
  }
  return true;
}

// The end points of the projected segment sa -> sb, in the formats of the
// record. False when there is nothing of it to draw.
#if SHAPOGFX3D_FIXED_POINT
static inline bool lineEnds(const ShadedVertex &sa, const ShadedVertex &sb,
                            const UnlitVertex &a, const UnlitVertex &b,
                            depth_bias_t bias, LineEnd &p, LineEnd &q) {
  // (the projection clamps the coordinates to what the setup takes)
  auto end = [bias](const ShadedVertex &s, const UnlitVertex &v, LineEnd &e) {
    e.x = s.sx.raw;
    e.y = s.sy.raw;
    e.a[A_Z] = recordDepth(s.z, bias);
    e.a[A_R] = v.r.raw << 8;  // 8.8 -> 8.16
    e.a[A_G] = v.g.raw << 8;
    e.a[A_B] = v.b.raw << 8;
  };
  end(sa, a, p);
  end(sb, b, q);
  return true;
}
#else
static inline bool lineEnds(const ShadedVertex &sa, const ShadedVertex &sb,
                            const UnlitVertex &a, const UnlitVertex &b,
                            depth_bias_t bias, LineEnd &p, LineEnd &q) {
  // Clip the segment to the guard band in screen space, where its depth and
  // color are linear (Liang-Barsky)
  const float pa[6] = {sa.sx, sa.sy, clampf(sa.z + bias, -120.0f, 120.0f),
                       a.r,   a.g,   a.b};
  const float pb[6] = {sb.sx, sb.sy, clampf(sb.z + bias, -120.0f, 120.0f),
                       b.r,   b.g,   b.b};
  float t0 = 0.0f, t1 = 1.0f;
  const float d[2] = {sb.sx - sa.sx, sb.sy - sa.sy};
  for (int axis = 0; axis < 2; axis++) {
    for (float sign : {1.0f, -1.0f}) {
      // sign * (p + t * d) <= GUARD
      const float num = GUARD - sign * pa[axis], den = sign * d[axis];
      if (den == 0.0f) {
        if (num < 0.0f) return false;
      } else if (den > 0.0f) {
        t1 = std::min(t1, num / den);
      } else {
        t0 = std::max(t0, num / den);
      }
    }
  }
  if (!(t0 <= t1)) return false;
  auto end = [&](float t) -> LineEnd {
    float e[6];
    for (int k = 0; k < 6; k++) e[k] = pa[k] + (pb[k] - pa[k]) * t;
    return {
        fixF(e[0], FIX_ONE, SCREEN_MAX),
        fixF(e[1], FIX_ONE, SCREEN_MAX),
        {fixF(e[2], Z_ONE, Z_MAX_FP), fixF(e[3], FIX_ONE, COLOR_MAX_FP),
         fixF(e[4], FIX_ONE, COLOR_MAX_FP), fixF(e[5], FIX_ONE, COLOR_MAX_FP)}};
  };
  p = end(t0);
  q = end(t1);
  return true;
}
#endif

void Graphics3D::emitLine(UnlitVertex a, UnlitVertex b, const Material *mat) {
  // Clip against the near plane (visible: z <= -zNear)
  const view_t zn = nearViewOf(projQ_, zNear_);
  const bool aIn = a.view.z <= zn, bIn = b.view.z <= zn;
  if (!aIn && !bIn) return;
  if (aIn != bIn) {
    const fraction_t t = clipFraction(zn, a.view.z, b.view.z);
    UnlitVertex c;
    c.view = lerpTo(a.view, b.view, t);
    c.r = lerpTo(a.r, b.r, t);
    c.g = lerpTo(a.g, b.g, t);
    c.b = lerpTo(a.b, b.b, t);
    (aIn ? b : a) = c;
  }
  ShadedVertex sa, sb;
  if (!project(a.view, sa) || !project(b.view, sb)) return;
#if SHAPOGFX3D_GOURAUD
  const bool smooth = !(a.r == b.r && a.g == b.g && a.b == b.b);
#else
  const bool smooth = false;  // flat shading: the first end point
#endif
  LineEnd p, q;
  if (!lineEnds(sa, sb, a, b, depthBiasOf(depthBias_), p, q)) return;

  TriHead h;
  unlitHeader(h, mat, TriFlags::LINE, smooth);
  h.sortKey = sortKeyOf(midView(a.view.z, b.view.z));
  h.layer = layerByte();
  const bool depth = !(h.layer & LayerId::NO_DEPTH);
  PlaneSet ps;
  ps.fr = color8(a.r);
  ps.fg = color8(a.g);
  ps.fb = color8(a.b);
  if (setupLine(p, q, screenW_, screenH_, attrMask(depth, smooth, false), h,
                ps)) {
    storePrimitive(h, ps, smooth, false);
  }
}
#endif  // SHAPOGFX3D_LINES

void Graphics3D::emitPoint(const UnlitVertex &a, const Material *mat) {
  if (a.view.z > nearViewOf(projQ_, zNear_)) return;
  ShadedVertex sv;
  if (!project(a.view, sv)) return;
  const int32_t z = recordDepth(sv.z, depthBiasOf(depthBias_));
  const int size = pointSize_;
  // Square of `size` pixels centered on the point
  const int x0 = pointOrigin(sv.sx, size);
  const int y0 = pointOrigin(sv.sy, size);
  const uint8_t r = color8(a.r), g = color8(a.g), b = color8(a.b);
  const int16_t sortKey = sortKeyOf(a.view.z);
  if (x0 + size <= 0 || x0 >= (int)screenW_) return;
  const int yMin = std::max(y0, 0);
  const int yMax = std::min(y0 + size - 1, (int)screenH_ - 1);
  if (yMin > yMax) return;

  TriHead h;
  unlitHeader(h, mat, TriFlags::POINT, false);
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  h.gw[0] = x0;
  h.gw[1] = size;
  h.gw[2] = (int32_t)((uint32_t)x0 << 16);
  h.gm[0] = h.gm[1] = h.gm[2] = 0;
#else
  h.geo.point.x0 = x0;
  h.geo.point.size = size;
#endif
  h.sortKey = sortKey;
  h.yMin = (coord_t)yMin;
  h.yMax = (coord_t)yMax;
  h.yMid = h.yMin;
#if SHAPOGFX3D_COMPACT_RECORDS < 2
  h.xa = (int16_t)x0;
#endif
  h.layer = layerByte();
  PlaneSet ps;
  ps.p[A_Z] = {z, 0, 0};
  ps.fr = r;
  ps.fg = g;
  ps.fb = b;
  storePrimitive(h, ps, false, false);
}

#endif  // SHAPOGFX3D_UNLIT

// One vertex of a buffer. A buffer of plain vertices is used in place; a
// packed one is decoded into `tmp`, which the caller owns. The vertex cache
// means this happens once per vertex and primitive.
static inline const Vertex &vertexAt(const VertexBuffer &vb, uint16_t i,
                                     Vertex &tmp) {
  if (vb.vertices) return vb.vertices[i];
  if (vb.fixed) {
    const FixedVertex &f = vb.fixed[i];
    constexpr float POS = 1.0f / 65536.0f, NRM = 1.0f / 32768.0f;
    tmp.position = {f.position[0] * POS, f.position[1] * POS,
                    f.position[2] * POS};
    tmp.normal = {f.normal[0] * NRM, f.normal[1] * NRM, f.normal[2] * NRM};
    tmp.uv = {f.uv[0] * PACKED_UV_SCALE, f.uv[1] * PACKED_UV_SCALE};
    tmp.color = f.color;
    return tmp;
  }
  const PackedVertex &p = vb.packed[i];
  tmp.position = {p.position[0] * vb.scale.x + vb.bias.x,
                  p.position[1] * vb.scale.y + vb.bias.y,
                  p.position[2] * vb.scale.z + vb.bias.z};
  tmp.normal = {p.normal[0] * PACKED_NORMAL_SCALE,
                p.normal[1] * PACKED_NORMAL_SCALE,
                p.normal[2] * PACKED_NORMAL_SCALE};
  tmp.uv = {p.uv[0] * PACKED_UV_SCALE, p.uv[1] * PACKED_UV_SCALE};
  tmp.color = gfx2d::makeColor(p.color[0], p.color[1], p.color[2]);
  return tmp;
}

#if SHAPOGFX3D_FIXED_POINT
// The fixed-point stage's input, from any of the three forms. A FixedVertex
// is copied and a PackedVertex is decoded in integers when the primitive
// setup is at hand (its scale and bias in 16.16; the unlit path passes none
// and takes the float decoding); a float Vertex is converted here, once per
// vertex and primitive.
static inline const VertexQ &vertexAtQ(const VertexBuffer &vb, uint16_t i,
                                       const PrimSetup *ps, VertexQ &tmp) {
  if (vb.fixed) {
    const FixedVertex &f = vb.fixed[i];
    for (int k = 0; k < 3; k++) {
      tmp.p[k] = f.position[k];
      tmp.n[k] = f.normal[k];
    }
    tmp.u = (int32_t)f.uv[0] << 6;  // 1/1024 -> 16.16
    tmp.v = (int32_t)f.uv[1] << 6;
    tmp.color = f.color;
    return tmp;
  }
  if (!vb.vertices && ps) {
    const PackedVertex &p = vb.packed[i];
    for (int k = 0; k < 3; k++) {
      // position (int16) x scale (2^(16 + sh)) -> 16.16, then the bias
      tmp.p[k] = clampFix((mulFit(p.position[k], ps->scaleQ[k]) >> ps->scaleSh[k]) +
                              ps->biasQ[k],
                          INT32_MAX);
      // 1/127 -> Q15: 32768 / 127 = 258.016
      tmp.n[k] = (int32_t)p.normal[k] * 258;
    }
    tmp.u = (int32_t)p.uv[0] << 6;  // 1/1024 -> 16.16
    tmp.v = (int32_t)p.uv[1] << 6;
    tmp.color = gfx2d::makeColor(p.color[0], p.color[1], p.color[2]);
    return tmp;
  }
  Vertex ftmp;
  const Vertex &v = vertexAt(vb, i, ftmp);
  tmp.p[0] = fToFix(v.position.x, FP_SHIFT, INT32_MAX);
  tmp.p[1] = fToFix(v.position.y, FP_SHIFT, INT32_MAX);
  tmp.p[2] = fToFix(v.position.z, FP_SHIFT, INT32_MAX);
  tmp.n[0] = fToFix(v.normal.x, NORMAL_SHIFT, 1 << 18);
  tmp.n[1] = fToFix(v.normal.y, NORMAL_SHIFT, 1 << 18);
  tmp.n[2] = fToFix(v.normal.z, NORMAL_SHIFT, 1 << 18);
  tmp.u = fToFix(v.uv.x, FP_SHIFT, 1 << 30);
  tmp.v = fToFix(v.uv.y, FP_SHIFT, 1 << 30);
  tmp.color = v.color;
  return tmp;
}
static inline const StageVertex &stageVertexAt(const VertexBuffer &vb,
                                               uint16_t i, const PrimSetup *ps,
                                               StageVertex &tmp) {
  return vertexAtQ(vb, i, ps, tmp);
}
#else
static inline const StageVertex &stageVertexAt(const VertexBuffer &vb,
                                               uint16_t i, const PrimSetup *,
                                               StageVertex &tmp) {
  return vertexAt(vb, i, tmp);
}
#endif

// ---------------------------------------------------------------------------
// Skinning (SHAPOGFX3D_SKIN)
//
// A skinned vertex is moved by the weighted sum of its joints' matrices (3 x
// 4), applied to its position and its normal, which is then made unit length
// again; a vertex with one joint takes its matrix as it is. A weight on a
// joint beyond the matrices given is dropped and the others are scaled up to
// make up for it (a vertex with none is left as stored). This is done when the
// vertex is fetched, before the vertex stage, so the vertex cache keeps the
// result and everything downstream (lights, vertex shaders, depth maps) sees
// the moved vertex.

#if SHAPOGFX3D_SKIN
#if SHAPOGFX3D_FIXED_POINT
static void skinVertex(VertexQ &v, const SkinVertex &s, const MatQ *joints,
                       int count) {
  // The matrix: Q18 rotation and scale, 16.16 translation
  MatQ blend;
  const MatQ *m = &blend;
  if (!s.weights[1]) {  // one joint
    if (!s.weights[0] || s.joints[0] >= count) return;
    m = &joints[s.joints[0]];
  } else {
    int total = 0;
    for (int i = 0; i < 4 && s.weights[i]; i++) {
      if (s.joints[i] < count) total += s.weights[i];
    }
    if (!total) return;
    for (int k = 0; k < 9; k++) blend.r[k] = 0;
    for (int k = 0; k < 3; k++) blend.t[k] = 0;
    for (int i = 0; i < 4 && s.weights[i]; i++) {
      if (s.joints[i] >= count) continue;
      // The weight in Q16: x 257 / 256 turns 255 into 65535
      const int32_t w = total == 255 ? (int32_t)s.weights[i] * 257
                                     : (int32_t)s.weights[i] * 65535 / total;
      const MatQ &j = joints[s.joints[i]];
      for (int k = 0; k < 9; k++) {
        blend.r[k] += (int32_t)(arch::mul64(j.r[k], w) >> 16);
      }
      for (int k = 0; k < 3; k++) {
        blend.t[k] += (int32_t)(arch::mul64(j.t[k], w) >> 16);
      }
    }
  }
  const int32_t px = v.p[0], py = v.p[1], pz = v.p[2];
  const int32_t nx = v.n[0], ny = v.n[1], nz = v.n[2];
  for (int r = 0; r < 3; r++) {
    v.p[r] = clampFix(((arch::mul64(m->r[r], px) + arch::mul64(m->r[3 + r], py) +
                        arch::mul64(m->r[6 + r], pz)) >>
                       MAT_SHIFT) +
                          m->t[r],
                      INT32_MAX);
  }
  int64_t n[3];
  for (int r = 0; r < 3; r++) {
    n[r] = (arch::mul64(m->r[r], nx) + arch::mul64(m->r[3 + r], ny) +
            arch::mul64(m->r[6 + r], nz)) >>
           MAT_SHIFT;
  }
  int32_t q[3];
  normalizeQ15(n[0], n[1], n[2], q);
  v.n[0] = q[0];
  v.n[1] = q[1];
  v.n[2] = q[2];
}
#else
static void skinVertex(Vertex &v, const SkinVertex &s, const mat4f *joints,
                       int count) {
  float blend[16];
  const float *m = blend;
  if (!s.weights[1]) {  // one joint
    if (!s.weights[0] || s.joints[0] >= count) return;
    m = joints[s.joints[0]].m;
  } else {
    int total = 0;
    for (int i = 0; i < 4 && s.weights[i]; i++) {
      if (s.joints[i] < count) total += s.weights[i];
    }
    if (!total) return;
    for (int k = 0; k < 16; k++) blend[k] = 0.0f;
    const float unit = 1.0f / (float)total;
    for (int i = 0; i < 4 && s.weights[i]; i++) {
      if (s.joints[i] >= count) continue;
      const float w = (float)s.weights[i] * unit;
      const float *j = joints[s.joints[i]].m;
      for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 3; r++) blend[c * 4 + r] += w * j[c * 4 + r];
      }
    }
  }
  const vec3f p = v.position, n = v.normal;
  v.position = {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
  v.normal = normalize(vec3f{m[0] * n.x + m[4] * n.y + m[8] * n.z,
                             m[1] * n.x + m[5] * n.y + m[9] * n.z,
                             m[2] * n.x + m[6] * n.y + m[10] * n.z});
}
#endif

// The input of the vertex stage for vertex i: as stageVertexAt(), moved by
// its joints when the primitive is skinned
static inline const StageVertex &skinnedVertexAt(const VertexBuffer &vb,
                                                 uint16_t i,
                                                 const PrimSetup &ps,
                                                 StageVertex &tmp) {
  const StageVertex &in = stageVertexAt(vb, i, &ps, tmp);
  if (!ps.weights) return in;
  if (&in != &tmp) tmp = in;
  skinVertex(tmp, ps.weights[i], ps.skin, ps.joints);
  return tmp;
}
#else
static inline const StageVertex &skinnedVertexAt(const VertexBuffer &vb,
                                                 uint16_t i,
                                                 const PrimSetup &ps,
                                                 StageVertex &tmp) {
  return stageVertexAt(vb, i, &ps, tmp);
}
#endif  // SHAPOGFX3D_SKIN

const CachedVertex &Graphics3D::fetchVertex(const VertexBuffer &vb, uint16_t vi,
                                            const PrimSetup &ps) {
  static const CachedVertex INVALID = {};  // ok == false: drops the triangle
  if (vi >= vb.vertexCount) {  // out-of-range index: the triangle is dropped
    badIndices_++;
    return INVALID;
  }
  CachedVertex &cv = vcache_[vi & (VCACHE_SIZE - 1)];
  if (cv.tag != vi) {
#if SHAPOGFX3D_SHADER
    if (ps.mat->shader && ps.mat->shader->vertex) {
      StageVertex in;
      shadeVertexCustom(skinnedVertexAt(vb, vi, ps, in), vi, vb, ps, cv);
      cv.tag = vi;
      return cv;
    }
#endif
    StageVertex tmp;
    shadeVertex(skinnedVertexAt(vb, vi, ps, tmp), ps, cv);
    cv.tag = vi;
  }
  return cv;
}

#if SHAPOGFX3D_UNLIT
bool Graphics3D::fetchUnlitVertex(const VertexBuffer &vb, uint16_t vi,
                                  const PrimSetup &ps, UnlitVertex &out) {
  if (vi >= vb.vertexCount) {
    badIndices_++;
    return false;
  }
  StageVertex tmp;
  const StageVertex *in = &stageVertexAt(vb, vi, nullptr, tmp);
#if SHAPOGFX3D_SKIN
  if (ps.weights) {
    if (in != &tmp) tmp = *in;
    skinVertex(tmp, ps.weights[vi], ps.skin, ps.joints);
    in = &tmp;
  }
#endif
  unlitVertex(*in, ps, out);
  return true;
}
#endif

#if SHAPOGFX3D_TEXTURE
#if !SHAPOGFX3D_ENV_MAP_DISC
// The left and the right edge of an environment map are the same direction,
// and the zenith and the nadir are the whole top and bottom edge. So the
// interpolation between two vertices has to take the shorter way around, and
// at a pole the azimuth jumps: a vertex there has any azimuth, and around a
// triangle that contains it they add up to a whole turn.
__attribute__((noinline)) void Graphics3D::emitEnvTriangle(
    const CachedVertex &a, const CachedVertex &b, const CachedVertex &c,
    const PrimSetup &ps) {
  if (!a.ok || !b.ok || !c.ok) return;
#if SHAPOGFX3D_FIXED_POINT
  using Num = int32_t;
  const Num w = ps.texWq << FP_SHIFT, h = ps.texHq << FP_SHIFT;
  auto num = [](texel_t t) { return t.raw; };
  auto texel = [](Num v) { return texel_t::fromRaw(v); };
#else
  using Num = float;
  const Num w = ps.texW, h = ps.texH;
  auto num = [](texel_t t) { return t; };
  auto texel = [](Num v) { return v; };
#endif
  Num u[3] = {num(a.sv.u), num(b.sv.u), num(c.sv.u)};
  // Most triangles see a small part of the horizon, away from the seam
  if (std::max({u[0], u[1], u[2]}) - std::min({u[0], u[1], u[2]}) <= w / 8) {
    emitTriangle(a, b, c, ps);
    return;
  }
  const Num half = w / 2;
  auto nearest = [&](Num v, Num to) {  // v, by whole turns, next to `to`
    return v - to > half ? v - w : to - v > half ? v + w : v;
  };
  const Num v[3] = {num(a.sv.v), num(b.sv.v), num(c.sv.v)};
  Num pole[3];  // the distance from the nearer pole
  for (int i = 0; i < 3; i++) pole[i] = std::min(v[i], h - v[i]);
  int k = pole[1] < pole[0] ? 1 : 0;
  if (pole[2] < pole[k]) k = 2;
  const int i = k == 2 ? 0 : k + 1, j = k == 0 ? 2 : k - 1;
  u[j] = nearest(u[j], u[i]);
  u[k] = nearest(u[k], u[i]);
  // The pole is inside, or the vertex nearest to it so close that its azimuth
  // means little: it takes the one in the middle of the others, which keep
  // theirs, so that the edge between them agrees with the neighbor's
  const Num d = u[k] - u[j];
  if (d > half || -d > half || pole[k] < std::min(pole[i], pole[j]) / 4) {
    u[k] = u[i] + (u[j] - u[i]) / 2;
  }
  if (u[0] == num(a.sv.u) && u[1] == num(b.sv.u) && u[2] == num(c.sv.u)) {
    emitTriangle(a, b, c, ps);
    return;
  }
  CachedVertex f[3] = {a, b, c};
  for (int n = 0; n < 3; n++) f[n].sv.u = texel(u[n]);
  emitTriangle(f[0], f[1], f[2], ps);
}

#else  // SHAPOGFX3D_ENV_MAP_DISC (deprecated)
// The zenith is the whole rim of an environment map, so interpolating between
// the coordinates of reflections on different sides of it cuts through the
// disc: a patch of horizon or even ground in the middle of the sky. The
// functions below work on p = 2 uv - 1, the position in the disc, with q =
// p.p = (1 + R.y) / 2, the height of the reflection.

// How far (in q) the interpolation may sink below the truth midway between
// two vertices
static constexpr float ENV_SAG_MAX = 0.05f;

// Whether the truth midway between the positions a and b is that much higher
// than the interpolation. h = (p, sqrt(1 - q)) is the unit vector halfway
// between straight down and the reflection; h and -h stand for the same one,
// and the great circle between two of them, by way of the nearer of h and -h,
// for the reflections in between.
static bool envSags(const vec2f &a, const vec2f &b) {
  const vec2f m = (a + b) * 0.5f;
  const float hh = (1.0f - dot(a, a)) * (1.0f - dot(b, b));
  const float d = dot(a, b) + std::sqrt(std::fmax(0.0f, hh));
  if (d < 0.0f) return true;  // nearer by way of -h: over the zenith
  // The mean of the two h has the squared length s2, so q is qm / s2 there
  const float qm = dot(m, m), s2 = (1.0f + d) * 0.5f;
  return qm * (1.0f - s2) > ENV_SAG_MAX * s2;
}

__attribute__((noinline)) void Graphics3D::emitEnvTriangle(
    const CachedVertex &a, const CachedVertex &b, const CachedVertex &c,
    const PrimSetup &ps) {
  if (!a.ok || !b.ok || !c.ok) return;
  const CachedVertex *const cv[3] = {&a, &b, &c};
#if SHAPOGFX3D_FIXED_POINT
  using Num = int32_t;
  constexpr int SHIFT = 14;  // Q14, whose sums of squares fit 32 bits
  constexpr Num SAG = (Num)(ENV_SAG_MAX * (float)(1 << (2 * SHIFT)));
  constexpr float UNIT = 1.0f / (1 << SHIFT);
  const int shU = gfx2d::log2Floor(ps.texWq) + FP_SHIFT - SHIFT - 1;
  const int shV = gfx2d::log2Floor(ps.texHq) + FP_SHIFT - SHIFT - 1;
#else
  using Num = float;
  constexpr Num SAG = ENV_SAG_MAX;
  constexpr float UNIT = 1.0f;
  const float su = 2.0f / ps.texW, sv = 2.0f / ps.texH;
#endif
  Num x[3], y[3], q[3];
  for (int i = 0; i < 3; i++) {
#if SHAPOGFX3D_FIXED_POINT
    x[i] = (cv[i]->sv.u.raw >> shU) - (1 << SHIFT);
    y[i] = (cv[i]->sv.v.raw >> shV) - (1 << SHIFT);
#else
    x[i] = cv[i]->sv.u * su - 1.0f;
    y[i] = cv[i]->sv.v * sv - 1.0f;
#endif
    q[i] = x[i] * x[i] + y[i] * y[i];
  }
  // First whether the interpolation sinks below both ends of an edge, which
  // few triangles do; below the horizon that may well be the truth
  bool sags = false;
  int low = 0;
  for (int i = 0; i < 3 && !sags; i++) {
    const int j = i == 2 ? 0 : i + 1;
    const Num mx = (x[i] + x[j]) / 2, my = (y[i] + y[j]) / 2;
    if (std::min(q[i], q[j]) - (mx * mx + my * my) <= SAG) continue;
    sags = envSags({(float)x[i] * UNIT, (float)y[i] * UNIT},
                   {(float)x[j] * UNIT, (float)y[j] * UNIT});
    low = q[i] < q[j] ? i : j;  // q > SAG
  }
  if (!sags) {
    emitTriangle(a, b, c, ps);
    return;
  }
  // Keep the height of each reflection but turn them all to the azimuth of
  // the lowest, where the azimuth matters most: the interpolation then stays
  // within their heights, and those agree with the neighboring triangles
  for (int i = 0; i < 3; i++) {
    if (q[i] < q[low] && q[i] > SAG) low = i;  // (straight down has none)
  }
  CachedVertex f[3] = {a, b, c};
  for (int i = 0; i < 3; i++) {
    if (i == low) continue;
    const float g = std::sqrt((float)q[i] / (float)q[low]);
    const float u = ((float)x[low] * UNIT * g + 1.0f) * 0.5f * ps.texW;
    const float v = ((float)y[low] * UNIT * g + 1.0f) * 0.5f * ps.texH;
    f[i].sv.u = toTexel(u);
    f[i].sv.v = toTexel(v);
  }
  emitTriangle(f[0], f[1], f[2], ps);
}
#endif  // SHAPOGFX3D_ENV_MAP_DISC
#endif  // SHAPOGFX3D_TEXTURE

void Graphics3D::putTriangle(const CachedVertex &a, const CachedVertex &b,
                             const CachedVertex &c, const PrimSetup &ps) {
#if SHAPOGFX3D_DEPTH_MAP
  if (depthMapOpen_) {
    putDepthMapTriangle(a, b, c, ps);
    if (depthMapFlags_ & DepthMapFlags::MAP_ONLY) return;
  }
#endif
#if SHAPOGFX3D_TEXTURE
  if (ps.envMap) {
    emitEnvTriangle(a, b, c, ps);
    return;
  }
#endif
  emitTriangle(a, b, c, ps);
}

void Graphics3D::putPrimitive(const Primitive &prim) {
  if (!recBase_) return;
  const Material *mat = prim.material ? prim.material : curMat_;
  if (!mat) return;
  if (!prim.vertexBuffer || !prim.indices) return;
  const VertexBuffer &vb = *prim.vertexBuffer;
  if (!vb.vertices && !vb.packed && !vb.fixed) return;
  PrimSetup ps;
  setupPrimitive(mat, vb, ps);
  putPrimitiveWith(prim, mat, ps);
}

// The per-primitive constants of the vertex stage for material `mat` and
// the vertex buffer `vb` under the current matrix. A caller that adds several
// primitives of the same material, matrix and buffer form (putCube()) computes
// them once.
void Graphics3D::setupPrimitive(const Material *mat, const VertexBuffer &vb,
                                PrimSetup &ps) {
  (void)vb;
#if SHAPOGFX3D_FIXED_POINT
  refreshFixed();
#endif
#if SHAPOGFX3D_SKIN
  ps.weights = nullptr;
  ps.joints = 0;
  ps.skin = nullptr;
  if (vb.weights && skin_) {
#if SHAPOGFX3D_FIXED_POINT
    // Converted once per setSkin(), like the current matrix (refreshFixed())
    if (!skinQReady_) {
      for (int j = 0; j < skinCount_; j++) {
        const float *m = skin_[j].m;
        MatQ &q = skinQ_[j];
        for (int c = 0; c < 3; c++) {
          for (int r = 0; r < 3; r++) {
            q.r[c * 3 + r] = fToFix(m[c * 4 + r], MAT_SHIFT, INT32_MAX);
          }
        }
        for (int r = 0; r < 3; r++) q.t[r] = fToFix(m[12 + r], FP_SHIFT, INT32_MAX);
      }
      skinQReady_ = true;
    }
    ps.skin = skinQ_;
#else
    ps.skin = skin_;
#endif
    ps.weights = vb.weights;
    ps.joints = skinCount_;
  }
#endif
  ps.mat = mat;
  ps.tex = materialTexture(mat);
  ps.texW = ps.tex ? (float)ps.tex->width : 0.0f;
  ps.texH = ps.tex ? (float)ps.tex->height : 0.0f;
#if SHAPOGFX3D_SHADER
  ps.shader = shaderHandle(mat->shader);
  ps.uv = !ps.tex && ps.shader && (mat->shader->flags & ShaderFlags::UV);
  if (ps.uv) ps.texW = ps.texH = 1.0f;
#endif
  ps.envMap = ps.tex && (mat->flags & MaterialFlags::ENV_MAP);
  setupHeaders(ps);
  ps.lit = envEnabled_ || lightEnabled_;
  ps.viewNormal = ps.envMap;
  ps.lightModel = {0, 0, 0};
#if SHAPOGFX3D_FIXED_POINT
  // (the light in model space changes with the matrix and with the light,
  // not with the primitive: its float arithmetic is done once for the
  // primitives of an object)
  ps.lightModelQ[0] = ps.lightModelQ[1] = ps.lightModelQ[2] = 0;
  if (lightEnabled_) {
    if (lightModelDirty_) {
      lightModel_ = {0, 0, 0};
      lightModelOk_ = lightToModelSpace(cur_, lightDir_, lightModel_);
      lightModelQ_[0] = fToFix(lightModel_.x, LIGHT_SHIFT, INT32_MAX);
      lightModelQ_[1] = fToFix(lightModel_.y, LIGHT_SHIFT, INT32_MAX);
      lightModelQ_[2] = fToFix(lightModel_.z, LIGHT_SHIFT, INT32_MAX);
      lightModelDirty_ = false;
    }
    ps.lightModel = lightModel_;
    for (int k = 0; k < 3; k++) ps.lightModelQ[k] = lightModelQ_[k];
    if (!lightModelOk_) ps.viewNormal = true;
  }
#else
  if (lightEnabled_ && !lightToModelSpace(cur_, lightDir_, ps.lightModel)) {
    ps.viewNormal = true;
  }
#endif
#if SHAPOGFX3D_FIXED_POINT
  ps.amb[0] = fToFix(mat->ambient.r, COLOR_SHIFT, 1 << 15);
  ps.amb[1] = fToFix(mat->ambient.g, COLOR_SHIFT, 1 << 15);
  ps.amb[2] = fToFix(mat->ambient.b, COLOR_SHIFT, 1 << 15);
  ps.dif[0] = fToFix(mat->diffuse.r, COLOR_SHIFT, 1 << 15);
  ps.dif[1] = fToFix(mat->diffuse.g, COLOR_SHIFT, 1 << 15);
  ps.dif[2] = fToFix(mat->diffuse.b, COLOR_SHIFT, 1 << 15);
  ps.alpha256 = fToFix(clamp01(mat->diffuse.a), 8, 256);
  ps.texWq = (int32_t)ps.texW;
  ps.texHq = (int32_t)ps.texH;
  ps.depthBias = fToFix(depthBias_, Z_SHIFT, 1 << 30);
  ps.vertexColor = (mat->flags & MaterialFlags::VERTEX_COLOR) != 0;
  ps.add = mat->blendMode == BlendMode::ADD;
  if (!vb.vertices && !vb.fixed) {  // packed: decoded in integers
    const float scale[3] = {vb.scale.x, vb.scale.y, vb.scale.z};
    const float bias[3] = {vb.bias.x, vb.bias.y, vb.bias.z};
    for (int k = 0; k < 3; k++) {
      // scale x 2^(16 + sh) in [2^29, 2^30): sh = 13 - floor(log2 |scale|),
      // at least 0 (a huge scale stays 16.16) and at most 46 (fToFix's
      // range; a scale below 2^-33 model units is as good as zero)
      const float s = scale[k];
      int sh = 0;
      if (s == s && s != 0.0f) {
        sh = 13 - floatExponent(std::fabs(s));
        sh = sh < 0 ? 0 : (sh > 46 ? 46 : sh);
      }
      ps.scaleQ[k] = fToFix(s * pow2f(FP_SHIFT + sh), 0, INT32_MAX);
      ps.scaleSh[k] = (uint8_t)sh;
      ps.biasQ[k] = fToFix(bias[k], FP_SHIFT, INT32_MAX);
    }
  }
#endif
}

// Add the primitive `prim` (checked by putPrimitive()) with the constants ps
void Graphics3D::putPrimitiveWith(const Primitive &prim, const Material *mat,
                                  const PrimSetup &ps) {
  const VertexBuffer &vb = *prim.vertexBuffer;
  const uint16_t *idx = prim.indices;
  int n = prim.indexCount;

  // Vertex cache: avoid re-transforming vertices shared by several triangles
  // (strips, fans, indexed meshes). Invalidated per primitive.
  for (int i = 0; i < VCACHE_SIZE; i++) vcache_[i].tag = NONE;
  auto fetch = [&](uint16_t vi) -> const CachedVertex & {
    // The common case, a vertex in the cache, without a call (a valid entry
    // has passed the check of the index; NONE marks an empty one)
    const CachedVertex &cv = vcache_[vi & (VCACHE_SIZE - 1)];
    if (cv.tag == vi && vi != NONE) return cv;
    return fetchVertex(vb, vi, ps);
  };
  // Two vertices of one triangle that share a cache entry would overwrite
  // each other while in use: such a triangle (rare) takes copies
  auto putCopies = [&](uint16_t ia, uint16_t ib, uint16_t ic)
                       __attribute__((noinline)) {
    const CachedVertex a = fetch(ia), b = fetch(ib), c = fetch(ic);
    putTriangle(a, b, c, ps);
  };
  auto put = [&](uint16_t ia, uint16_t ib, uint16_t ic) {
    constexpr unsigned MASK = VCACHE_SIZE - 1;
    if (!((ia ^ ib) & MASK) || !((ib ^ ic) & MASK) || !((ia ^ ic) & MASK)) {
      putCopies(ia, ib, ic);
    } else {
      putTriangle(fetch(ia), fetch(ib), fetch(ic), ps);
    }
  };

  switch (prim.type) {
    case PrimitiveType::TRIANGLES:
      for (int i = 0; i + 2 < n; i += 3) {
        put(idx[i], idx[i + 1], idx[i + 2]);
      }
      break;
    case PrimitiveType::TRIANGLE_STRIP:
      for (int i = 2; i < n; i++) {
        if (i & 1) {
          put(idx[i - 1], idx[i - 2], idx[i]);
        } else {
          put(idx[i - 2], idx[i - 1], idx[i]);
        }
      }
      break;
    case PrimitiveType::TRIANGLE_FAN:
      for (int i = 2; i < n; i++) {
        put(idx[0], idx[i - 1], idx[i]);
      }
      break;
    case PrimitiveType::POINTS:
    case PrimitiveType::LINES:
    case PrimitiveType::LINE_STRIP:
    case PrimitiveType::LINE_LOOP: {
#if SHAPOGFX3D_UNLIT
      // Unlit vertices are cheap, so they are computed on the fly (no cache)
      auto fetchUnlit = [&](uint16_t vi, UnlitVertex &out) -> bool {
        return fetchUnlitVertex(vb, vi, ps, out);
      };
      UnlitVertex a, b;
      (void)a, (void)b;
      if (prim.type == PrimitiveType::POINTS) {
#if SHAPOGFX3D_POINTS
        for (int i = 0; i < n; i++) {
          if (fetchUnlit(idx[i], a)) emitPoint(a, mat);
        }
#endif
      } else {
#if SHAPOGFX3D_LINES
        if (prim.type == PrimitiveType::LINES) {
          for (int i = 0; i + 1 < n; i += 2) {
            if (fetchUnlit(idx[i], a) && fetchUnlit(idx[i + 1], b))
              emitLine(a, b, mat);
          }
        } else {
          for (int i = 1; i < n; i++) {
            if (fetchUnlit(idx[i - 1], a) && fetchUnlit(idx[i], b))
              emitLine(a, b, mat);
          }
          if (prim.type == PrimitiveType::LINE_LOOP && n > 2) {
            if (fetchUnlit(idx[n - 1], a) && fetchUnlit(idx[0], b))
              emitLine(a, b, mat);
          }
        }
#endif
      }
#endif  // SHAPOGFX3D_UNLIT
      break;
    }
  }
}

void Graphics3D::putCube(const vec3f &center, const vec3f &size, int divs) {
  if (!recBase_ || !curMat_) return;
  divs = std::min(std::max(divs, 1), 64);
  // One vertex-stage setup (light in model space, fixed-point material
  // colors) for all 6 x divs x divs quads: they share material and matrix
  PrimSetup ps;
  {
    const VertexBuffer any = {0, nullptr};
    setupPrimitive(curMat_, any, ps);
  }

  static const int8_t FACE_NORMALS[6][3] = {
      {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
  };
  // Four corners of each face, counter-clockwise when seen from outside (signs
  // of a unit cube)
  static const int8_t FACE_CORNERS[6][4][3] = {
      {{1, -1, 1}, {1, -1, -1}, {1, 1, -1}, {1, 1, 1}},      // +X
      {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},  // -X
      {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}},      // +Y
      {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}},  // -Y
      {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},      // +Z
      {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},  // -Z
  };
  static const vec2f FACE_UVS[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
  static const uint16_t QUAD_INDICES[6] = {0, 1, 2, 0, 2, 3};

  vec3f half = size * 0.5f;
  const float invDivs = 1.0f / (float)divs;

  for (int f = 0; f < 6; f++) {
    vec3f corner[4];
    for (int i = 0; i < 4; i++) {
      corner[i] = {
          center.x + half.x * FACE_CORNERS[f][i][0],
          center.y + half.y * FACE_CORNERS[f][i][1],
          center.z + half.z * FACE_CORNERS[f][i][2],
      };
    }
    vec3f normal = {(float)FACE_NORMALS[f][0], (float)FACE_NORMALS[f][1],
                    (float)FACE_NORMALS[f][2]};
    // corner[0] is the origin, corner[0]->corner[1] the u axis,
    // corner[0]->corner[3] the v axis
    vec3f du = corner[1] - corner[0];
    vec3f dv = corner[3] - corner[0];
    vec2f duvU = FACE_UVS[1] - FACE_UVS[0];
    vec2f duvV = FACE_UVS[3] - FACE_UVS[0];

    // Split the face into divs x divs quads (UVs of intermediate points are
    // interpolated)
    for (int j = 0; j < divs; j++) {
      for (int i = 0; i < divs; i++) {
        float u0 = (float)i * invDivs, u1 = (float)(i + 1) * invDivs;
        float v0 = (float)j * invDivs, v1 = (float)(j + 1) * invDivs;
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};

        Vertex quad[4];
        for (int k = 0; k < 4; k++) {
          quad[k].position = corner[0] + du * us[k] + dv * vs[k];
          quad[k].normal = normal;
          quad[k].uv = FACE_UVS[0] + duvU * us[k] + duvV * vs[k];
          quad[k].color = VERTEX_WHITE;
        }
        VertexBuffer vb = {4, quad};
        Primitive prim = {PrimitiveType::TRIANGLES, 0, 6, &vb, QUAD_INDICES,
                          nullptr};
        putPrimitiveWith(prim, curMat_, ps);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Rendering

// Header of the record an entry points to
static inline const TriHead *recOf(const uint8_t *base, unsigned shift,
                                   TriEntry e) {
  return (const TriHead *)(base + ((size_t)e << shift));
}

// Sort n entries by the sort keys of their records, keeping the order of equal
// keys: translucent primitives ascending (farthest first, the order they are
// composited in), opaque ones descending (nearest first). The spans of opaque
// ones find their place by depth in any order, but one behind those already
// there is dropped at once, while one in front has to cut them. How the two
// kinds mix does not matter: render() places the translucent spans of a row
// after its opaque ones.
//
// This is a radix sort of the 16-bit key in two passes of 8 bits through
// `tmp` (n entries), with `count` for the histogram. The second pass is
// skipped when the high bytes of all sort keys are equal (a shallow scene; it
// would only separate the two kinds), which leaves a copy back instead. Two
// to four sequential passes over the entries, against the n log n key fetches
// of a comparison sort.
static void sortEntries(TriEntry *e, int n, TriEntry *tmp, uint16_t *count,
                        const uint8_t *base, unsigned shift) {
  if (n < 2) return;
  auto key = [base, shift](TriEntry a) -> uint32_t {
    const TriHead &t = *recOf(base, shift, a);
    return (uint16_t)((uint16_t)t.sortKey ^
                      ((t.flags & TriFlags::OPAQUE) ? 0x7FFFu : 0x8000u));
  };
  // Pass 1: the low byte, and the range of the high byte
  std::memset(count, 0, 256 * sizeof(uint16_t));
  uint32_t hiMin = 255, hiMax = 0;
  for (int i = 0; i < n; i++) {
    count[key(e[i]) & 255u]++;
    const uint32_t hi = (uint16_t)recOf(base, shift, e[i])->sortKey >> 8;
    hiMin = std::min(hiMin, hi);
    hiMax = std::max(hiMax, hi);
  }
  uint16_t sum = 0;
  for (int b = 0; b < 256; b++) {
    const uint16_t c = count[b];
    count[b] = sum;
    sum = (uint16_t)(sum + c);
  }
  for (int i = 0; i < n; i++) tmp[count[key(e[i]) & 255u]++] = e[i];
  if (hiMin == hiMax) {
    std::memcpy(e, tmp, (size_t)n * sizeof(TriEntry));
    return;
  }
  // Pass 2: the high byte, back into e
  std::memset(count, 0, 256 * sizeof(uint16_t));
  for (int i = 0; i < n; i++) count[key(tmp[i]) >> 8]++;
  sum = 0;
  for (int b = 0; b < 256; b++) {
    const uint16_t c = count[b];
    count[b] = sum;
    sum = (uint16_t)(sum + c);
  }
  for (int i = 0; i < n; i++) e[count[key(tmp[i]) >> 8]++] = tmp[i];
}

void Graphics3D::beginRender() {
  // Sort each layer: its translucent primitives farthest first, the opaque
  // ones nearest first (see sortEntries()). Depth order between opaque spans
  // of the same layer is resolved by the depth test at span insertion, so
  // this sort determines the compositing order of translucent primitives and
  // saves work on the opaque ones; between layers the order the layers were
  // opened in decides. Only the entries are permuted, never the records.
  if (!recBase_) return;
  deriveDepthConstants();
  // The links of each context go between the entries and the records
  uint16_t *link =
      (uint16_t *)(recBase_ + (size_t)triCount_ * sizeof(TriEntry));
  for (int c = 0; c < contextCount_; c++) {
    RenderContext &rc = contexts_[c];
    rc.peak = 0;
    rc.dropped = 0;
    rc.link = link + (size_t)c * (size_t)triCount_;
  }
  linkedCount_ = triCount_;
  // The links of context 0 are unused until render(), so they take the
  // entries between the passes of the sort (a layer has at most triCount_)
  const uint8_t *base = recBase_;
  uint16_t count[256];
  for (int i = 0; i < layerCount_; i++) {
    if (layers_[i].id & LayerId::NO_DEPTH) continue;  // kept in the order added
    const int first = layers_[i].first;
    const int last = (i + 1 < layerCount_) ? layers_[i + 1].first : triCount_;
    sortEntries(entries_ + first, last - first, link, count, base, recShift_);
  }
  // The row range of every entry, in the sorted order: render() builds its
  // scanline lists from this contiguous array rather than from the header of
  // each record, which is scattered over the buffer and read once per call
  yRange_ = (int16_t *)(link + (size_t)contextCount_ * (size_t)triCount_);
  for (int p = 0; p < triCount_; p++) {
    const TriHead &t = *recOf(base, recShift_, entries_[p]);
    yRange_[2 * p] = t.yMin;
    yRange_[2 * p + 1] = t.yMax;
  }
}

void Graphics3D::endRender() {}

static SHAPOGFX3D_HOT_ATTR Span *allocSpan(RenderContext &rc, int capacity) {
  if (rc.count >= capacity) {
    rc.dropped++;
    return nullptr;
  }
  return &rc.pool[rc.count++];
}

// Advance the left end of a span by n pixels
static inline void spanAdvance(Span &sp, int n) {
  sp.x0 = (coord_t)(sp.x0 + n);
}

// Depth (8.24, or 1.15 with SHAPOGFX3D_DEPTH_BITS 16) of a record whose layer
// has depth at pixel (x, yi). PartZ directly follows the header in every such
// layout (TriRec<true, G, T>).
static inline int32_t depthAt(const TriHead &h, int x, int yi) {
  const PartZ &z = static_cast<const TriRec<true, false, false> &>(h);
  const int ox = x - refColumn(h), oy = yi - h.yMin;
#if SHAPOGFX3D_DEPTH_BITS == 16
  const int32_t d = (int32_t)((uint32_t)(int32_t)z.zdx * (uint32_t)ox +
                              (uint32_t)(int32_t)z.zdy * (uint32_t)oy);
  return (int32_t)z.z0 * 2 + (d >> z.zsh);
#elif SHAPOGFX3D_COMPACT_Z
  const uint32_t d = (uint32_t)(int32_t)z.zdx * (uint32_t)ox +
                     (uint32_t)(int32_t)z.zdy * (uint32_t)oy;
  return (int32_t)((uint32_t)z.z0 + (d << (z.z0 & 15)));
#else
  return z.z.at(ox, oy);
#endif
}

// Does primitive a come before b where their depths are equal? Of two opaque
// ones the first is seen, and a translucent one is seen in front of an opaque
// one unless it is the first. That is the one whose vertices are farther on
// average, else the one added earlier: records are allocated downwards. (Not
// the order of the entries, which differs for opaque primitives.)
static inline bool precedes(const TriHead &a, const TriHead &b) {
  return a.sortKey != b.sortKey ? a.sortKey < b.sortKey : &a > &b;
}

// Is frag nearer than e at the pixel at the center of the overlap [ox0, ox1)
// on row yi?
//
// Spans reach the list in layer order, so a span whose layer differs from
// another one's belongs to a later layer and is by definition the nearer one;
// inside a layer without depth the later span wins for the same reason. Only
// within a layer that has depth are the two depths compared, each evaluated
// from its record's depth plane.
static inline bool fragNearer(const Span &frag, const Span &e, int ox0, int ox1,
                              int yi) {
  if (frag.lay != e.lay) return true;
  if (frag.lay & LayerId::NO_DEPTH) return true;
  const int xc = (ox0 + ox1 - 1) >> 1;
  const int32_t df = depthAt(*frag.tri, xc, yi), de = depthAt(*e.tri, xc, yi);
  return df != de ? df < de : precedes(*frag.tri, *e.tri);
}

// Remove the range [ox0, ox1) from list element e = *pp.
// Returns the position at which to continue scanning (after the remaining part,
// or the rest of e).
static SHAPOGFX3D_HOT_ATTR Span **cutSpan(RenderContext &rc, int capacity,
                                          Span **pp, int ox0, int ox1) {
  Span *e = *pp;
  bool leftRemains = e->x0 < ox0;
  bool rightRemains = e->x1 > ox1;
  if (leftRemains && rightRemains) {
    // Hole in the middle: split the right part into a new span (dropped if the
    // pool is full)
    Span *r = allocSpan(rc, capacity);
    if (r) {
      *r = *e;
      spanAdvance(*r, ox1 - r->x0);
      r->next = e->next;
      e->next = r;
    }
    e->x1 = (coord_t)ox0;
    return &e->next;
  } else if (leftRemains) {
    e->x1 = (coord_t)ox0;
    return &e->next;
  } else if (rightRemains) {
    spanAdvance(*e, ox1 - e->x0);
    return pp;
  } else {
    *pp = e->next;  // fully covered: remove
    e->x1 = e->x0;  // and mark it, for the hints of insertOpaque()
    return pp;
  }
}

#if SHAPOGFX3D_BLEND

// Append (part of) a span [sp.x0, x1) to the translucent list
// (in the node *reuse if not null, which is then taken)
static SHAPOGFX3D_HOT_ATTR void appendTranslucent(RenderContext &rc,
                                                  int capacity, const Span &sp,
                                                  int x1, Span *&reuse) {
  Span *n = reuse;
  if (n) {
    reuse = nullptr;
  } else {
    n = allocSpan(rc, capacity);
  }
  if (!n) return;  // pool overflow: drop this span
  *n = sp;
  n->x1 = (coord_t)x1;
  n->next = nullptr;
  if (rc.transTail) {
    rc.transTail->next = n;
  } else {
    rc.transHead = n;
  }
  rc.transTail = n;
}

#endif  // SHAPOGFX3D_BLEND

// Insert an opaque span into the list sorted by x.
// Overlaps with existing spans are resolved by comparing depth at the center of
// the overlap and removing the farther part. Because this does not rely on the
// per-triangle sort order, large and small polygons are ordered correctly too.
//
// The search for the first span that reaches past frag.x0 starts after the
// hint of frag.x0's group of columns, a span that ends before the group, if
// that span is still in the list (a removed span is marked by x0 == x1;
// spans in the list are never empty and only ever shrink, so a hint stays
// valid as long as its span is listed). A group without one borrows the hint
// of the nearest of the HINT_REACH groups to its left, which ends before this
// group too. The search leaves the last span it passed that ends before the
// group as the new hint, and an inserted span becomes the hint of the first
// group that starts at or after its end, so that the next span to the right
// need not walk the row from its left end.
static SHAPOGFX3D_HOT_ATTR void insertOpaque(RenderContext &rc, int capacity,
                                             Span &frag, int yi) {
  const int g = frag.x0 >> HINT_SHIFT;
  const int gx = g << HINT_SHIFT;
  Span *h = nullptr;
  Span **pp = &rc.opaque;
  for (int k = g, last = std::max(g - HINT_REACH, 0); k >= last; k--) {
    Span *c = rc.hint[k];
    if (c && c->x0 < c->x1) {
      h = c;
      pp = &h->next;
      break;
    }
  }
  while (*pp && (*pp)->x1 <= frag.x0) {
    Span *e = *pp;
    if (e->x1 <= gx) h = e;
    pp = &e->next;
  }
  rc.hint[g] = h;
  while (*pp && (*pp)->x0 < frag.x1) {
    Span *e = *pp;
    int ox0 = std::max(e->x0, frag.x0);
    int ox1 = std::min(e->x1, frag.x1);
    if (fragNearer(frag, *e, ox0, ox1, yi)) {
      pp = cutSpan(rc, capacity, pp, ox0, ox1);
    } else {
      // The part sticking out to the left of e is final (elements before it are
      // done)
      if (frag.x0 < ox0) {
        Span *n = allocSpan(rc, capacity);
        if (n) {
          *n = frag;
          n->x1 = (coord_t)ox0;
          n->next = e;
          *pp = n;
          pp = &n->next;
        }
      }
      if (frag.x1 > ox1) {
        spanAdvance(frag, ox1 - frag.x0);
        pp = &e->next;
      } else {
        return;  // the rest is completely hidden
      }
    }
  }
  if (frag.x0 < frag.x1) {
    Span *n = allocSpan(rc, capacity);
    if (n) {
      *n = frag;
      n->next = *pp;
      *pp = n;
      rc.hint[(n->x1 + HINT_COLUMNS - 1) >> HINT_SHIFT] = n;
    }
  }
}

#if SHAPOGFX3D_BLEND

// Is the translucent span t behind the opaque span o where they overlap
// ([ox0, ox1) on row yi)? The later layer wins, and so does the primitive
// added later in a layer without depth; else the depths decide, and
// precedes() where they are equal.
static inline bool behindOpaque(const Span &t, const Span &o, int ox0, int ox1,
                                int yi) {
  if (t.lay != o.lay) {
    return (t.lay & LayerId::INDEX) < (o.lay & LayerId::INDEX);
  }
  if (t.lay & LayerId::NO_DEPTH) return t.tri > o.tri;  // (added earlier)
  const int xc = (ox0 + ox1 - 1) >> 1;
  const int32_t dt = depthAt(*t.tri, xc, yi), dop = depthAt(*o.tri, xc, yi);
  return dt != dop ? dop < dt : precedes(*t.tri, *o.tri);
}

// Add a translucent span to the translucent list, excluding the parts hidden
// by nearer opaque spans. Called once the opaque list of the row is final.
// The search starts at *start, a link of the opaque list before every span
// that reaches past frag.x0. `node` holds frag in the pool and takes its
// first piece.
static SHAPOGFX3D_HOT_ATTR void insertTranslucent(RenderContext &rc,
                                                  int capacity, Span &frag,
                                                  int yi, Span **start,
                                                  Span *node) {
  Span **pp = start;
  while (*pp && (*pp)->x1 <= frag.x0) pp = &(*pp)->next;
  while (*pp && (*pp)->x0 < frag.x1) {
    Span *e = *pp;
    int ox0 = std::max(e->x0, frag.x0);
    int ox1 = std::min(e->x1, frag.x1);
    if (!behindOpaque(frag, *e, ox0, ox1, yi)) {
      pp = &e->next;  // translucent is nearer: keep both
      continue;
    }
    if (frag.x0 < ox0) appendTranslucent(rc, capacity, frag, ox0, node);
    if (frag.x1 > ox1) {
      spanAdvance(frag, ox1 - frag.x0);
      pp = &e->next;
    } else {
      return;
    }
  }
  if (frag.x0 < frag.x1) appendTranslucent(rc, capacity, frag, frag.x1, node);
}

// Insert the translucent spans of the row, pending in insertion order, now
// that its opaque spans are final: each is tested against those only, and
// no opaque span has to clip the translucent ones that came before it. The
// hints become, per group of columns, the link of the opaque list after
// which a search for a span from that group starts.
static SHAPOGFX3D_HOT_ATTR void insertPending(RenderContext &rc, int capacity,
                                             Span *pending, int rx0, int rx1,
                                             int yi) {
  Span **const hint = rc.hint;
  Span *e = rc.opaque, *before = nullptr;
  for (int g = rx0 >> HINT_SHIFT; (g << HINT_SHIFT) < rx1; g++) {
    while (e && e->x1 <= (g << HINT_SHIFT)) {
      before = e;
      e = e->next;
    }
    hint[g] = before;
  }
  for (Span *t = pending; t;) {
    Span *next = t->next;
    Span frag = *t;
    Span *const h = hint[frag.x0 >> HINT_SHIFT];
    insertTranslucent(rc, capacity, frag, yi, h ? &h->next : &rc.opaque, t);
    t = next;
  }
}

#endif  // SHAPOGFX3D_BLEND

// Span builders: the pixel range a primitive covers on row yi, limited to
// [rx0, rx1). They read the header only and use 32-bit arithmetic only.

// Triangle: the pixels whose centers lie between the two edges crossing the
// row center (the top->middle edge covers the rows before yMid, the
// middle->bottom edge the rows from yMid on)
static inline bool makeTriSpan(const TriHead &t, int yi, int rx0, int rx1,
                               Span &out) {
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  auto edge = [&](int k, int row0) {
    const int32_t w = t.gw[k];
    const uint32_t s = (uint32_t)(int32_t)t.gm[k] << (w & 31);
    return (int32_t)((uint32_t)w + s * (uint32_t)(yi - row0));
  };
#else
  const TriGeo &g = t.geo.tri;
  auto edge = [&](int k, int row0) {
    return (int32_t)((uint32_t)g.x[k] +
                     (uint32_t)g.slope[k] * (uint32_t)(yi - row0));
  };
#endif
  const int32_t xLong = edge(2, t.yMin);
  const int32_t xShort = (yi < t.yMid) ? edge(0, t.yMin) : edge(1, t.yMid);
  const bool leftLong = (t.flags & TriFlags::LEFT_LONG) != 0;
  const int32_t xl = leftLong ? xLong : xShort;
  const int32_t xr = leftLong ? xShort : xLong;
  // Fill the pixels whose centers (xi + 0.5) fall inside [xl, xr)
  int xi0 = (xl - FP_HALF + 0xFFFF) >> FP_SHIFT;
  int xi1 = (xr - FP_HALF + 0xFFFF) >> FP_SHIFT;
  xi0 = std::max(xi0, rx0);
  xi1 = std::min(xi1, rx1);
  if (xi0 >= xi1) return false;
  out.x0 = (coord_t)xi0;
  out.x1 = (coord_t)xi1;
  return true;
}

#if SHAPOGFX3D_LINES
// Line segment a -> b on pixel row yi: one pixel per row for steep lines, one
// pixel per column (a horizontal run) for shallow lines, so the coverage
// matches a Bresenham line. Both end points are drawn.
static bool makeLineSpan(const TriHead &t, int yi, int rx0, int rx1,
                         Span &out) {
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  struct {
    int32_t ax, ay, bx, by, dxdy, xRef;
  } g;
  g.ax = t.gw[0];
  g.bx = t.gw[1];
  g.ay = (int32_t)(((uint32_t)(int32_t)t.gm[1] << 16) |
                   (((uint32_t)t.gw[2] & 0xFF) << 8));
  g.by = (int32_t)(((uint32_t)(int32_t)t.gm[2] << 16) |
                   ((uint32_t)t.gw[2] & 0xFF00));
  g.dxdy = (int32_t)((uint32_t)(int32_t)t.gm[0] << (t.gw[0] & 31));
  {
    // x at the center of row floor(ay) (steep) or at y = floor(ay) + 1
    const int32_t y = (int32_t)((uint32_t)(int32_t)t.gm[1] << 16) +
                      ((t.flags & TriFlags::STEEP) ? FP_HALF : (1 << 16));
    g.xRef = (int32_t)((uint32_t)g.ax +
                       (uint32_t)(((int64_t)g.dxdy * (y - g.ay)) >> FP_SHIFT));
  }
#else
  const LineGeo &g = t.geo.line;
#endif
  const int r0 = g.ay >> FP_SHIFT;  // row of a
  auto xAtRow = [&](int k) {        // x at row (r0 + k) of xRef's kind
    return (int32_t)((uint32_t)g.xRef + (uint32_t)g.dxdy * (uint32_t)k);
  };
  int c0, c1;
  if (t.flags & TriFlags::STEEP) {
    // Steep: the pixel at the row center, the parameter kept within the
    // segment
    const int32_t yc = ((int32_t)yi << FP_SHIFT) + FP_HALF;
    const int32_t x = yc <= g.ay ? g.ax : (yc >= g.by ? g.bx : xAtRow(yi - r0));
    c0 = x >> FP_SHIFT;
    c1 = c0 + 1;
    if (c0 < rx0 || c0 >= rx1) return false;
  } else {
    // Shallow: columns whose center's y falls into [yi, yi + 1)
    const int ca = g.ax >> FP_SHIFT, cb = g.bx >> FP_SHIFT;
    const int cMin = std::min(ca, cb), cMax = std::max(ca, cb);
    if (g.ay == g.by) {
      c0 = cMin;
      c1 = cMax + 1;
    } else {
      // x at the top and the bottom of the row, kept within the segment
      int32_t xA =
          ((int32_t)yi << FP_SHIFT) <= g.ay ? g.ax : xAtRow(yi - r0 - 1);
      int32_t xB =
          ((int32_t)(yi + 1) << FP_SHIFT) >= g.by ? g.bx : xAtRow(yi - r0);
      if (xA > xB) std::swap(xA, xB);
      c0 = (xA - FP_HALF + 0xFFFF) >> FP_SHIFT;  // ceil(x - 0.5)
      c1 = (xB - FP_HALF + 0xFFFF) >> FP_SHIFT;
      // The rows of the end points always include the end point pixels
      if (yi == r0) {
        c0 = std::min(c0, ca);
        c1 = std::max(c1, ca + 1);
      }
      if (yi == (g.by >> FP_SHIFT)) {
        c0 = std::min(c0, cb);
        c1 = std::max(c1, cb + 1);
      }
      c0 = std::max(c0, cMin);
      c1 = std::min(c1, cMax + 1);
    }
    c0 = std::max(c0, rx0);
    c1 = std::min(c1, rx1);
    if (c0 >= c1) return false;
  }
  out.x0 = (coord_t)c0;
  out.x1 = (coord_t)c1;
  return true;
}
#endif  // SHAPOGFX3D_LINES

#if SHAPOGFX3D_POINTS
// Point: a square with its leftmost column at x0
static inline bool makePointSpan(const TriHead &t, int rx0, int rx1,
                                 Span &out) {
#if SHAPOGFX3D_COMPACT_RECORDS >= 2
  const int x0 = t.gw[0], size = t.gw[1];
#else
  const int x0 = t.geo.point.x0, size = t.geo.point.size;
#endif
  const int c0 = std::max(x0, rx0);
  const int c1 = std::min(x0 + size, rx1);
  if (c0 >= c1) return false;
  out.x0 = (coord_t)c0;
  out.x1 = (coord_t)c1;
  return true;
}
#endif  // SHAPOGFX3D_POINTS

// Span of primitive t on row yi, limited to [rx0, rx1). Returns false when
// it covers no pixel there.
static inline bool makeSpan(const TriHead &t, int yi, int rx0, int rx1,
                            Span &out) {
  bool ok;
#if SHAPOGFX3D_LINES
  if (t.flags & TriFlags::LINE) {
    ok = makeLineSpan(t, yi, rx0, rx1, out);
  } else
#endif
#if SHAPOGFX3D_POINTS
      if (t.flags & TriFlags::POINT) {
    ok = makePointSpan(t, rx0, rx1, out);
  } else
#endif
  {
    ok = makeTriSpan(t, yi, rx0, rx1, out);
  }
  out.lay = t.layer;
  out.tri = &t;
  out.next = nullptr;
  return ok;
}

// ---------------------------------------------------------------------------
// Pixel processing (fixed point)
//
// The loop is specialized for every combination of blend mode x texture format
// x flat (constant color) x output format, so that the inner loop contains no
// branches and no unnecessary interpolation.

// Texel fetch: returns the texel as native RGB565 and its 4-bit alpha (15 when
// the format has no alpha). `row` points to the start of the texel row.
template <TexFmt T>
struct TexSampler;

template <>
struct TexSampler<TexFmt::NONE> {  // never called (untextured spans skip the
                                   // fetch)
  static inline uint32_t fetch(const uint8_t *, uint32_t, uint32_t &a4) {
    a4 = 15;
    return 0;
  }
};

#if SHAPOGFX3D_TEXTURE

#if SHAPOGFX_FORMAT_GRAY1
template <>
struct TexSampler<TexFmt::GRAY1> {
  static inline uint32_t fetch(const uint8_t *row, uint32_t u, uint32_t &a4) {
    a4 = 15;
    return ((row[u >> 3] >> (7u - (u & 7u))) & 1u) ? 0xFFFFu : 0u;
  }
};
#endif
#if SHAPOGFX_FORMAT_RGB444
template <>
struct TexSampler<TexFmt::RGB444> {
  static inline uint32_t fetch(const uint8_t *row, uint32_t u, uint32_t &a4) {
    a4 = 15;
    const uint8_t *p = row + (u >> 1) * 3 + (u & 1u);
    uint32_t v = (u & 1u) ? (((uint32_t)(p[0] & 0x0Fu) << 8) | p[1])
                          : (((uint32_t)p[0] << 4) | (p[1] >> 4));
    return gfx2d::rgb444ToRgb565((uint16_t)v);
  }
};
#endif
#if SHAPOGFX_FORMAT_ARGB4444
template <>
struct TexSampler<TexFmt::ARGB4444> {
  static inline uint32_t fetch(const uint8_t *row, uint32_t u, uint32_t &a4) {
    uint32_t p = ((const uint16_t *)row)[u];
    a4 = p >> 12;
    return gfx2d::rgb444ToRgb565((uint16_t)(p & 0x0FFFu));
  }
};
#endif
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
template <>
struct TexSampler<TexFmt::RGB565_SWAPPED> {
  static inline uint32_t fetch(const uint8_t *row, uint32_t u, uint32_t &a4) {
    a4 = 15;
    return gfx2d::bswap16(((const uint16_t *)row)[u]);
  }
};
#endif
#if SHAPOGFX_FORMAT_RGB565
template <>
struct TexSampler<TexFmt::RGB565> {
  static inline uint32_t fetch(const uint8_t *row, uint32_t u, uint32_t &a4) {
    a4 = 15;
    return ((const uint16_t *)row)[u];
  }
};
#endif

#endif  // SHAPOGFX3D_TEXTURE

// Texture coordinate walker: (u, v) in 16.16 texels, wrapped with bit masks
// (width and height must be powers of two). fetchNext() returns the current
// texel and advances to the next pixel.
template <TexFmt T>
struct SoftTex {
  const uint8_t *tp;
  uint32_t uMask, vMask, tstride;
  int32_t u, v, du, dv;

  void init(const Texture &tex, int log2w, int log2h, int32_t u0, int32_t v0,
            int32_t du0, int32_t dv0) {
    uMask = (1u << log2w) - 1;
    vMask = (1u << log2h) - 1;
    tp = (const uint8_t *)tex.pixels;
    tstride = tex.stride;
    u = u0;
    v = v0;
    du = du0;
    dv = dv0;
  }
  void setStep(int32_t du0, int32_t dv0) {
    du = du0;
    dv = dv0;
  }
  inline uint32_t fetchNext(uint32_t &a4) {
    const uint8_t *row =
        tp + (size_t)((uint32_t)(v >> FIX_SHIFT) & vMask) * tstride;
    const uint32_t texel =
        TexSampler<T>::fetch(row, (uint32_t)(u >> FIX_SHIFT) & uMask, a4);
    u += du;
    v += dv;
    return texel;
  }
  // The current 16-bit texel as stored (no conversion), then advance
  inline uint16_t fetchRawNext() {
    const uint8_t *row =
        tp + (size_t)((uint32_t)(v >> FIX_SHIFT) & vMask) * tstride;
    const uint16_t texel = ((const uint16_t *)row)[(uint32_t)(u >> FIX_SHIFT) & uMask];
    u += du;
    v += dv;
    return texel;
  }
};

// Output format: pixel cursor, packing from 5/6/5 components, blending
template <PixelFormat OUT>
struct OutTraits;

#if SHAPOGFX_FORMAT_RGB565_SWAPPED
template <>
struct OutTraits<PixelFormat::RGB565_SWAPPED> {
  using Cursor = gfx2d::CursorRgb565Swapped;
  static inline uint32_t pack(uint32_t r5, uint32_t g6, uint32_t b5) {
    return gfx2d::makeRgb565(r5, g6, b5);
  }
  template <int SHIFT = 6>
  static inline uint32_t blend(uint32_t d, uint32_t s, uint32_t a) {
    return gfx2d::blendAlphaRgb565<SHIFT>((uint16_t)d, (uint16_t)s, a);
  }
  static inline uint32_t add(uint32_t d, uint32_t r5, uint32_t g6,
                             uint32_t b5) {
    return gfx2d::addSaturateRgb565((uint16_t)d, r5, g6, b5);
  }
};
#endif
#if SHAPOGFX_FORMAT_RGB565
template <>
struct OutTraits<PixelFormat::RGB565> {
  using Cursor = gfx2d::CursorRgb565;
  static inline uint32_t pack(uint32_t r5, uint32_t g6, uint32_t b5) {
    return gfx2d::makeRgb565(r5, g6, b5);
  }
  template <int SHIFT = 6>
  static inline uint32_t blend(uint32_t d, uint32_t s, uint32_t a) {
    return gfx2d::blendAlphaRgb565<SHIFT>((uint16_t)d, (uint16_t)s, a);
  }
  static inline uint32_t add(uint32_t d, uint32_t r5, uint32_t g6,
                             uint32_t b5) {
    return gfx2d::addSaturateRgb565((uint16_t)d, r5, g6, b5);
  }
};
#endif
#if SHAPOGFX_FORMAT_RGB444
template <>
struct OutTraits<PixelFormat::RGB444> {
  using Cursor = gfx2d::CursorRgb444;
  static inline uint32_t pack(uint32_t r5, uint32_t g6, uint32_t b5) {
    return gfx2d::makeRgb444(r5 >> 1, g6 >> 2, b5 >> 1);
  }
  template <int SHIFT = 6>
  static inline uint32_t blend(uint32_t d, uint32_t s, uint32_t a) {
    return gfx2d::blendAlphaRgb444<SHIFT>((uint16_t)d, (uint16_t)s, a);
  }
  static inline uint32_t add(uint32_t d, uint32_t r5, uint32_t g6,
                             uint32_t b5) {
    return gfx2d::addSaturateRgb444((uint16_t)d, r5 >> 1, g6 >> 2, b5 >> 1);
  }
};
#endif

// Vertex color of a span: interpolated per pixel (Gouraud shading) or
// constant over the span (flat shading)
struct SpanColor {
#if SHAPOGFX3D_GOURAUD
  int32_t r, g, b;     // 8.16 fixed point
  int32_t dr, dg, db;  // per-pixel step
  void setFlat(uint32_t r8, uint32_t g8, uint32_t b8) {
    r = (int32_t)r8 << FIX_SHIFT;
    g = (int32_t)g8 << FIX_SHIFT;
    b = (int32_t)b8 << FIX_SHIFT;
    dr = dg = db = 0;
  }
  void advance() { r += dr, g += dg, b += db; }
  void advance(int k) { r += dr * k, g += dg * k, b += db * k; }
  uint32_t r8() const { return (uint32_t)(r >> FIX_SHIFT) & 0xFFu; }
  uint32_t g8() const { return (uint32_t)(g >> FIX_SHIFT) & 0xFFu; }
  uint32_t b8() const { return (uint32_t)(b >> FIX_SHIFT) & 0xFFu; }
  uint32_t r5() const { return (uint32_t)(r >> 19) & 31u; }
  uint32_t g6() const { return (uint32_t)(g >> 18) & 63u; }
  uint32_t b5() const { return (uint32_t)(b >> 19) & 31u; }
#else
  uint32_t r, g, b;  // 0..255, constant
  void setFlat(uint32_t r8, uint32_t g8, uint32_t b8) {
    r = r8, g = g8, b = b8;
  }
  void advance() {}
  void advance(int) {}
  uint32_t r8() const { return r; }
  uint32_t g8() const { return g; }
  uint32_t b8() const { return b; }
  uint32_t r5() const { return r >> 3; }
  uint32_t g6() const { return g >> 2; }
  uint32_t b5() const { return b >> 3; }
#endif
};

// Texture coordinates of a span at its first pixel, as the walker takes them
struct SpanTex {
  const Texture *tex;
  uint8_t log2w, log2h, log2s;  // see PartTex
  int32_t u, v;                 // 16.16 texels
#if SHAPOGFX3D_PERSPECTIVE == 2
  int32_t uw, vw, iw;     // plane values (see IW_NORM)
  int32_t duw, dvw, diw;  // per-pixel steps
#if SHAPOGFX3D_SHADER
  bool affine;     // drawStandard(): (u, v) and these steps instead of the
  int32_t du, dv;  // planes
#endif
#else
  int32_t du, dv;
#endif
};

[[maybe_unused]] static inline int32_t addWrap(int32_t a, int32_t b) {
  return (int32_t)((uint32_t)a + (uint32_t)b);
}
[[maybe_unused]] static inline int32_t mulWrap(int32_t a, int b) {
  return (int32_t)((uint32_t)a * (uint32_t)b);
}

#if SHAPOGFX3D_PERSPECTIVE >= 1
// u (16.16 texels) = uw x 2^UW_SHIFT / iw in the formats of the texture
// planes (see IW_NORM). One normalized 32-bit division gives a 16-bit
// reciprocal of iw that the multiplications by uw and vw share
// (arch::mulShiftU16: a 32 x 16-bit product, two 16 x 16-bit ones on a
// Cortex-M0+).
struct PerspDiv {
  uint32_t r;
  int sh;
  explicit PerspDiv(int32_t iw) {
    // iw at a pixel lies within its primitive's vertex values, the largest
    // of which is in [2^IW_NORM, 2^(IW_NORM + 1)). Smaller ones are limited
    // to IW_MIN, where a primitive spans a depth ratio beyond 2^14.
    constexpr int32_t IW_MIN = 1 << (IW_NORM - 14);
    const uint32_t d = (uint32_t)(iw < IW_MIN ? IW_MIN : iw);
    const int n = __builtin_clz(d);      // 2 .. 17
    r = 0xFFFFFFFFu / ((d << n) >> 15);  // 2^(47 - n) / d, in (2^15, 2^16)
    sh = 47 - UW_SHIFT - n;              // 0 .. 15
  }
  int32_t operator()(int32_t uw) const { return arch::mulShiftU16(uw, r, sh); }
};
#endif

#if SHAPOGFX3D_PERSPECTIVE == 1 || \
    (SHAPOGFX3D_PERSPECTIVE == 2 && SHAPOGFX3D_SHADER)
// Texture coordinates of a span of n pixels, exact at the first and the last
// of them and affine in between
static inline void spanTexAffine(const PartTex &t, int ox, int oy, int n,
                                 int32_t &u, int32_t &v, int32_t &du,
                                 int32_t &dv) {
  const int32_t uw = texAt(t, 0, ox, oy), vw = texAt(t, 1, ox, oy);
  const int32_t iw = texAt(t, 2, ox, oy);
  const PerspDiv d0(iw);
  u = d0(uw);
  v = d0(vw);
  du = dv = 0;
  if (n > 1) {
    const int k = n - 1;
    const PerspDiv d1(addWrap(iw, mulWrap(texDx(t, 2), k)));
    du = (d1(addWrap(uw, mulWrap(texDx(t, 0), k))) - u) / k;
    dv = (d1(addWrap(vw, mulWrap(texDx(t, 1), k))) - v) / k;
  }
}
#endif

// Color and texture coordinates of a span of n pixels whose first pixel is
// (ox, oy) from the reference pixel of its record h. G: the color is
// interpolated, T: textured (the rasterizer's own variant); whether the
// record has a depth part is read from its layer, and the parts are reached
// through the layout offsets (see colorPartOffset()).
template <bool G, bool T>
static SHAPOGFX3D_HOT_ATTR void spanAttrs(const TriHead &h, int ox, int oy,
                                          int n, SpanColor &col, SpanTex &st) {
  (void)ox, (void)oy, (void)n, (void)st;  // unused by some configurations
  const bool depth = !(h.layer & LayerId::NO_DEPTH);
  const uint8_t *const rec = (const uint8_t *)&h;
  if constexpr (G) {
#if SHAPOGFX3D_GOURAUD
    const PartSmooth &t = *(const PartSmooth *)(rec + colorPartOffset(depth));
    // The plane values at pixel centers inside the primitive lie within
    // 0..255 up to the rounding of the 8.8 gradients, which can take the
    // last pixel of a span slightly outside (a fan fading to black at its
    // rim) and would wrap it around to full intensity. So both ends are
    // evaluated (8.8); where one lies outside 0..255 both are clamped and
    // the step is derived from them, which keeps every pixel in between.
    constexpr int32_t MAX88 = 255 << 8;
    auto clamp88 = [](int32_t v) {
      return v < 0 ? 0 : (v > MAX88 ? MAX88 : v);
    };
    int32_t c[3], d[3];
    for (int k = 0; k < 3; k++) {
      const int32_t v0 = (int32_t)((uint32_t)((int32_t)t.c0[k] * 4) +
                                   (uint32_t)(int32_t)t.dx[k] * (uint32_t)ox +
                                   (uint32_t)(int32_t)t.dy[k] * (uint32_t)oy);
      const int32_t v1 = (int32_t)((uint32_t)v0 + (uint32_t)(int32_t)t.dx[k] *
                                                      (uint32_t)(n - 1));
      const int32_t c0 = clamp88(v0), c1 = clamp88(v1);
      c[k] = c0 << 8;  // 8.8 -> 8.16 for the pixel loop
      d[k] = (c0 == v0 && c1 == v1) || n <= 1 ? (int32_t)t.dx[k] * 256
                                              : (c1 - c0) * 256 / (n - 1);
    }
    col.r = c[0];
    col.g = c[1];
    col.b = c[2];
    col.dr = d[0];
    col.dg = d[1];
    col.db = d[2];
#endif
  } else {
    const PartFlat &t = *(const PartFlat *)(rec + colorPartOffset(depth));
    col.setFlat(t.r, t.g, t.b);
  }
  if constexpr (T) {
    const PartTex &t = *(const PartTex *)(rec + texPartOffset<G>(depth));
    st.tex = t.tex;
    st.log2w = (uint8_t)texLog2W(t);
    st.log2h = (uint8_t)texLog2H(t);
    st.log2s = t.log2s;
#if SHAPOGFX3D_PERSPECTIVE == 2
    st.uw = texAt(t, 0, ox, oy);
    st.vw = texAt(t, 1, ox, oy);
    st.iw = texAt(t, 2, ox, oy);
    st.duw = texDx(t, 0);
    st.dvw = texDx(t, 1);
    st.diw = texDx(t, 2);
    const PerspDiv d(st.iw);
    st.u = d(st.uw);
    st.v = d(st.vw);
#if SHAPOGFX3D_SHADER
    st.affine = false;
#endif
#elif SHAPOGFX3D_PERSPECTIVE == 1
    // Vertical-only correction: (u, v) are exact at the first and the last
    // pixel and interpolated affinely in between
    spanTexAffine(t, ox, oy, n, st.u, st.v, st.du, st.dv);
#else
    st.u = texAt(t, 0, ox, oy);
    st.v = texAt(t, 1, ox, oy);
    st.du = texDx(t, 0);
    st.dv = texDx(t, 1);
#endif
  }
}

// The pixel loop: n pixels through cursor cur, colored by col, texels from
// tx (which st started)
template <BlendMode B, TexFmt T, bool FLAT, PixelFormat OUT, typename Tex>
static inline void rasterLoop(typename OutTraits<OUT>::Cursor &cur, int n,
                              uint32_t a64, SpanColor col, const SpanTex &st,
                              Tex &tx) {
  using O = OutTraits<OUT>;
  constexpr bool TEX = (T != TexFmt::NONE);
  constexpr bool TEXA = texFmtHasAlpha(T);
  (void)st;
  // The factor that takes a texel's 4-bit alpha to its opacity under a64 in
  // 0..1024 after a shift of 4: 1093 = ceil(1024 * 16 / (15 * 64))
  [[maybe_unused]] const uint32_t aMul = (a64 * 1093u + 32u) >> 6;

#if SHAPOGFX3D_GOURAUD
  // An opaque, untextured, smoothly shaded RGB565 span: red and green come
  // packed from arch::GouraudRG (the SIO interpolator on RP2), blue is
  // stepped here
  if constexpr (B == BlendMode::NONE && !TEX && !FLAT &&
                (OUT == PixelFormat::RGB565_SWAPPED ||
                 OUT == PixelFormat::RGB565)) {
    arch::GouraudRG rg;
    rg.init(col.r, col.g, col.dr, col.dg);
    int32_t b = col.b;
    const int32_t db = col.db;
    for (int i = 0; i < n; i++) {
      cur.write(rg.next() | (((uint32_t)b >> 19) & 31u));
      cur.next();
      b += db;
    }
    return;
  }
#endif

  uint32_t sr = col.r5();
  uint32_t sg = col.g6();
  uint32_t sb = col.b5();

  // Texels are modulated by the vertex color (0..255): (c + 1) * t >> 8
  // preserves the maximum value. A smooth span updates the color every
  // GSTEP pixels (SHAPOGFX3D_GOURAUD_STEP); when that is every pixel the
  // color is read from the walker as c * t + t (one multiply-accumulate)
  // instead of keeping c + 1 per channel.
  constexpr int GSTEP = (TEX && !FLAT) ? GOURAUD_STEP : 1;
  constexpr bool COLOR_PER_PIXEL = TEX && !FLAT && GSTEP == 1;
  uint32_t cr = col.r8() + 1, cg = col.g8() + 1, cb = col.b8() + 1;
  int gLeft = GSTEP;
  (void)gLeft, (void)cr, (void)cg, (void)cb;

#if SHAPOGFX3D_PERSPECTIVE == 2
  // Sub-spans of PERSPECTIVE_STEP pixels: (u, v) are exact at the sub-span
  // ends and interpolated linearly inside. uAcc/vAcc mirror the walker's
  // accumulators at the sub-span start.
  int32_t uw = st.uw, vw = st.vw, iw = st.iw;
  int32_t uAcc = 0, vAcc = 0, du = 0, dv = 0;
  int left = 0, prevM = 0;
  if constexpr (TEX) {
    uAcc = st.u;
    vAcc = st.v;
#if SHAPOGFX3D_SHADER
    if (st.affine) left = n;  // the walker has its steps
#endif
  }
#endif

  for (int i = 0; i < n; i++) {
    uint32_t a4 = 15;
    if constexpr (TEX) {
#if SHAPOGFX3D_PERSPECTIVE == 2
      if (left == 0) {
        uAcc += du * prevM;
        vAcc += dv * prevM;
        const int m = std::min(n - i, PERSPECTIVE_STEP);
        uw = addWrap(uw, mulWrap(st.duw, m));
        vw = addWrap(vw, mulWrap(st.dvw, m));
        iw = addWrap(iw, mulWrap(st.diw, m));
        const PerspDiv d(iw);
        const int32_t u1 = d(uw), v1 = d(vw);
        if (m == PERSPECTIVE_STEP) {
          du = (u1 - uAcc) / PERSPECTIVE_STEP;
          dv = (v1 - vAcc) / PERSPECTIVE_STEP;
        } else {
          du = (u1 - uAcc) / m;
          dv = (v1 - vAcc) / m;
        }
        tx.setStep(du, dv);
        left = prevM = m;
      }
      left--;
#endif
      const uint32_t texel = tx.fetchNext(a4);
      const uint32_t tr = texel >> 11, tg = (texel >> 5) & 63u,
                     tb = texel & 31u;
      if constexpr (COLOR_PER_PIXEL) {
        sr = (col.r8() * tr + tr) >> 8;
        sg = (col.g8() * tg + tg) >> 8;
        sb = (col.b8() * tb + tb) >> 8;
      } else {
        sr = (cr * tr) >> 8;
        sg = (cg * tg) >> 8;
        sb = (cb * tb) >> 8;
      }
    } else if constexpr (!FLAT) {
      sr = col.r5();
      sg = col.g6();
      sb = col.b5();
    }

    if (!TEXA || a4 != 0) {
      if constexpr (B == BlendMode::NONE) {
        cur.write(O::pack(sr, sg, sb));
      } else if constexpr (B == BlendMode::ALPHA) {
        if constexpr (TEXA) {
          // The texel's alpha under the opacity in 0..1024 by one multiply
          // (aMul from a64, see rasterSpanT), blended with its 10 bits
          const uint32_t a = (a4 * aMul) >> 4;
          cur.write(a >= 1024u ? O::pack(sr, sg, sb)
                               : O::template blend<10>(cur.read(), O::pack(sr, sg, sb), a));
        } else {
          cur.write(O::blend(cur.read(), O::pack(sr, sg, sb), a64));
        }
      } else {
        // a4 * 17 + (a4 >> 3) maps 0..15 to 0..256
        const uint32_t a256 = TEXA ? (a4 * 17u + (a4 >> 3)) : 256u;
        // Additive (color is pre-multiplied by opacity): saturating add per
        // channel
        if (TEXA) {
          sr = (sr * a256) >> 8;
          sg = (sg * a256) >> 8;
          sb = (sb * a256) >> 8;
        }
        cur.write(O::add(cur.read(), sr, sg, sb));
      }
    }
    cur.next();

    if constexpr (!FLAT) {
      if constexpr (GSTEP == 1) {
        col.advance();
      } else if (--gLeft == 0) {
        col.advance(GSTEP);
        cr = col.r8() + 1;
        cg = col.g8() + 1;
        cb = col.b8() + 1;
        gLeft = GSTEP;
      }
    }
  }
}

// A flat span of FLAT_ROW_MIN pixels or more blended over a row of RGB565 or
// added to it; shorter ones are as fast in the loop of rasterAttrsT(). Out of
// line, and with PIE not in the RAM of SHAPOGFX3D_HOT_ATTR: such spans are
// few, and inlined the kernels took 1 KB of it.
#if SHAPOGFX_PIE
#define SHAPOGFX3D_FLAT_ROW_ATTR
constexpr int FLAT_ROW_MIN = pie::LANES;
#else
#define SHAPOGFX3D_FLAT_ROW_ATTR SHAPOGFX3D_HOT_ATTR
constexpr int FLAT_ROW_MIN = 16;
#endif
template <BlendMode B, bool SWAP>
__attribute__((noinline)) SHAPOGFX3D_FLAT_ROW_ATTR static void paintFlatRow(
    uint16_t *d, int n, uint16_t color, uint32_t a64) {
#if SHAPOGFX_PIE
  if constexpr (B == BlendMode::ALPHA) {
    pie::blendConstRow<SWAP>(d, n, color, a64);
  } else {
    pie::addConstRow<SWAP>(d, n, color);
  }
#else
  if constexpr (B == BlendMode::ALPHA) {
    gfx2d::blendRowRgb565<SWAP>(d, n, color, a64);
  } else {
    gfx2d::addRowRgb565<SWAP>(d, n, color);
  }
#endif
}

// Rasterize n pixels starting at pixel x of `line`, with the opacity a64 and
// the color and texture coordinates of the first pixel.
// (The body of rasterSpanT() below.)
template <BlendMode B, TexFmt T, bool FLAT, PixelFormat OUT>
__attribute__((always_inline)) static inline void rasterAttrsT(
    uint8_t *line, int x, int n, uint32_t a64, SpanColor &col,
    const SpanTex &st) {
  using O = OutTraits<OUT>;
  constexpr bool TEX = (T != TexFmt::NONE);
  (void)st, (void)a64;

  typename O::Cursor cur;
  cur.init(line, x);

  // With equal vertex colors and no texture, the color is constant over the
  // span
  if constexpr (B == BlendMode::NONE && FLAT && !TEX) {
#if SHAPOGFX_PIE
    if constexpr (OUT == PixelFormat::RGB565_SWAPPED) {
      pie::fillRow((uint16_t *)line + x, n,
                   gfx2d::bswap16(O::pack(col.r5(), col.g6(), col.b5())));
      return;
    } else if constexpr (OUT == PixelFormat::RGB565) {
      pie::fillRow((uint16_t *)line + x, n,
                   (uint16_t)O::pack(col.r5(), col.g6(), col.b5()));
      return;
    }
#endif
    cur.fill(n, O::pack(col.r5(), col.g6(), col.b5()));
    return;
  }

  // ... and so is what is blended over it or added to it
  if constexpr (B != BlendMode::NONE && FLAT && !TEX &&
                (OUT == PixelFormat::RGB565_SWAPPED ||
                 OUT == PixelFormat::RGB565)) {
    if (n >= FLAT_ROW_MIN) {
      paintFlatRow<B, OUT == PixelFormat::RGB565_SWAPPED>(
          (uint16_t *)line + x, n,
          (uint16_t)O::pack(col.r5(), col.g6(), col.b5()), a64);
      return;
    }
  }

  if constexpr (TEX) {
#if SHAPOGFX3D_TEXTURE
    const Texture &tex = *st.tex;
#if SHAPOGFX3D_PERSPECTIVE == 2
    const int32_t u0 = st.u, v0 = st.v;
#if SHAPOGFX3D_SHADER
    const int32_t du0 = st.affine ? st.du : 0, dv0 = st.affine ? st.dv : 0;
#else
    const int32_t du0 = 0, dv0 = 0;  // set per sub-span
#endif
#else
    const int32_t u0 = st.u, v0 = st.v, du0 = st.du, dv0 = st.dv;
    // An opaque span of a texture in the target's own format under a white
    // flat color (unlit, white vertices) is the texels themselves: copied
    // without the unpacking and the color multiply of the general loop
    if constexpr (B == BlendMode::NONE && FLAT && !texFmtHasAlpha(T) &&
                  texFmtOf(OUT) == T) {
      if (col.r8() == 255 && col.g8() == 255 && col.b8() == 255) {
        SoftTex<T> tx;
        tx.init(tex, st.log2w, st.log2h, u0, v0, du0, dv0);
        uint16_t *out = (uint16_t *)line + x;
        for (int i = 0; i < n; i++) {
          out[i] = tx.fetchRawNext();
        }
        return;
      }
    }
#endif
#if SHAPOGFX_PIE && SHAPOGFX3D_PERSPECTIVE != 2
    // A 16-bit texture onto an RGB565 target, opaque or (ARGB4444) blended
    // with the texel alpha: the texels of a chunk are gathered as stored and
    // the kernel of pie.hpp modulates, packs and writes them, taking the
    // vertex color of a smoothly shaded span at the middle of each block of
    // 8 pixels (a Gouraud step of 8, see SHAPOGFX3D_GOURAUD_STEP)
    if constexpr ((OUT == PixelFormat::RGB565_SWAPPED ||
                   OUT == PixelFormat::RGB565) &&
                  (T == TexFmt::RGB565_SWAPPED || T == TexFmt::RGB565 ||
                   T == TexFmt::ARGB4444) &&
                  (B == BlendMode::NONE ||
                   (B == BlendMode::ALPHA && T == TexFmt::ARGB4444))) {
      if (n >= pie::LANES) {
        constexpr bool SWAP = OUT == PixelFormat::RGB565_SWAPPED;
        constexpr bool SWAP_TEX = T == TexFmt::RGB565_SWAPPED;
        constexpr pie::Tex PT = T != TexFmt::ARGB4444 ? pie::Tex::RGB565
                                : B == BlendMode::NONE ? pie::Tex::ARGB_SKIP
                                                       : pie::Tex::ARGB;
        constexpr int CHUNK = 64;
        const uint32_t aMul = (a64 * 1093u + 32u) >> 6;  // see rasterLoop
        SoftTex<T> tx;
        tx.init(tex, st.log2w, st.log2h, u0, v0, du0, dv0);
        uint16_t *out = (uint16_t *)line + x;
        alignas(16) uint16_t buf[CHUNK + pie::LANES];
        for (int i = 0; i < n; i += CHUNK) {
          const int k = std::min(CHUNK, n - i);
          uint16_t *bp = buf + pie::texelRowStart(out);
          for (int j = 0; j < k; j++) bp[j] = tx.fetchRawNext();
          pie::texelRow<SWAP, PT, SWAP_TEX>(
              out, buf, k, aMul,
              [&](int cnt, uint32_t &cr, uint32_t &cg, uint32_t &cb) {
                if constexpr (!FLAT) col.advance(cnt >> 1);
                cr = (col.r8() + 1) * 8;
                cg = (col.g8() + 1) * 8;
                cb = (col.b8() + 1) * 8;
                if constexpr (!FLAT) col.advance(cnt - (cnt >> 1));
              });
          out += k;
        }
        return;
      }
    }
#endif
#if SHAPOGFX3D_RP2_INTERP
    if constexpr (T == TexFmt::RGB565_SWAPPED || T == TexFmt::RGB565 ||
                  T == TexFmt::ARGB4444) {
      using InterpTex = arch::rp2::InterpTex<T == TexFmt::ARGB4444,
                                             T == TexFmt::RGB565_SWAPPED>;
      if (st.log2s != TEX_NO_INTERP) {
        InterpTex tx;
        tx.init(tex.pixels, st.log2w, st.log2h, st.log2s, u0, v0, du0, dv0);
        rasterLoop<B, T, FLAT, OUT>(cur, n, a64, col, st, tx);
        return;
      }
    }
#endif
    SoftTex<T> tx;
    tx.init(tex, st.log2w, st.log2h, u0, v0, du0, dv0);
    rasterLoop<B, T, FLAT, OUT>(cur, n, a64, col, st, tx);
#endif
  } else {
    SoftTex<TexFmt::NONE> tx;
    rasterLoop<B, T, FLAT, OUT>(cur, n, a64, col, st, tx);
  }
}

#if SHAPOGFX3D_ATTR_SPAN
// A span that brings its attributes with it instead of a triangle to evaluate
// them from (tri is null): what drawStandard() and fog hand to the
// rasterizers
struct AttrSpan : Span {
  uint32_t a64;
  SpanColor col;
  SpanTex st;
};
#endif

// Rasterize n pixels of span sp, on screen row yi, starting at pixel x of
// `line`. The span's attributes are evaluated here, from its record, at its
// first pixel.
template <BlendMode B, TexFmt T, bool FLAT, PixelFormat OUT>
static SHAPOGFX3D_HOT_ATTR void rasterSpanT(uint8_t *line, int x, int n,
                                            const Span &sp, int yi) {
  constexpr bool TEX = (T != TexFmt::NONE);
  SpanColor col;
  SpanTex st;
  uint32_t a64;
#if SHAPOGFX3D_ATTR_SPAN
  if (__builtin_expect(sp.tri == nullptr, 0)) {
    const AttrSpan &a = static_cast<const AttrSpan &>(sp);
    a64 = a.a64;
    col = a.col;
    if constexpr (TEX) st = a.st;
  } else
#endif
  {
    const TriHead &h = *sp.tri;
    a64 = h.alpha64;
    spanAttrs<!FLAT, TEX>(h, sp.x0 - refColumn(h), yi - h.yMin, n, col,
                          st);
  }
  rasterAttrsT<B, T, FLAT, OUT>(line, x, n, a64, col, st);
}

using RasterFn = void (*)(uint8_t *, int, int, const Span &, int);
using FillFn = void (*)(uint8_t *, int, int, uint32_t);

template <PixelFormat OUT>
static SHAPOGFX3D_HOT_ATTR void fillLineT(uint8_t *line, int x, int n,
                                          uint32_t native) {
#if SHAPOGFX_PIE
  if constexpr (OUT == PixelFormat::RGB565_SWAPPED) {
    pie::fillRow((uint16_t *)line + x, n, gfx2d::bswap16((uint16_t)native));
    return;
  } else if constexpr (OUT == PixelFormat::RGB565) {
    pie::fillRow((uint16_t *)line + x, n, (uint16_t)native);
    return;
  }
#endif
  typename OutTraits<OUT>::Cursor cur;
  cur.init(line, x);
  cur.fill(n, native);
}

// GCC ignores a section attribute on a function template but honours it on
// an explicit instantiation, so with SHAPOGFX3D_HOT_INSTANTIATE the span
// functions the tables below select are instantiated here, explicitly, with
// SHAPOGFX3D_HOT_ATTR. The rows mirror the tables' own.
#ifndef SHAPOGFX3D_HOT_INSTANTIATE
#define SHAPOGFX3D_HOT_INSTANTIATE 0
#endif
#if SHAPOGFX3D_HOT_INSTANTIATE
// The attribute evaluation, where the compiler keeps it out of line
#define SHAPOGFX3D_HOT_ATTRS(G, T)                                          \
  template SHAPOGFX3D_HOT_ATTR void spanAttrs<G, T>(const TriHead &, int, int, \
                                                    int, SpanColor &, SpanTex &);
SHAPOGFX3D_HOT_ATTRS(false, false)
#if SHAPOGFX3D_GOURAUD
SHAPOGFX3D_HOT_ATTRS(true, false)
#endif
#if SHAPOGFX3D_TEXTURE
SHAPOGFX3D_HOT_ATTRS(false, true)
#if SHAPOGFX3D_GOURAUD
SHAPOGFX3D_HOT_ATTRS(true, true)
#endif
#endif
#undef SHAPOGFX3D_HOT_ATTRS
#define SHAPOGFX3D_HOT_INST(B, T, FLAT, OUT)                      \
  template SHAPOGFX3D_HOT_ATTR void rasterSpanT<B, T, FLAT, OUT>( \
      uint8_t *, int, int, const Span &, int);
#if SHAPOGFX3D_GOURAUD
#define SHAPOGFX3D_HOT_SMOOTH(B, T, OUT) SHAPOGFX3D_HOT_INST(B, T, false, OUT)
#else
#define SHAPOGFX3D_HOT_SMOOTH(B, T, OUT)
#endif
#if SHAPOGFX3D_BLEND
#define SHAPOGFX3D_HOT_PAIR(B, T, OUT) \
  SHAPOGFX3D_HOT_SMOOTH(B, T, OUT) SHAPOGFX3D_HOT_INST(B, T, true, OUT)
#else
#define SHAPOGFX3D_HOT_PAIR(B, T, OUT)
#endif
#define SHAPOGFX3D_HOT_ROW(OUT, T)                   \
  SHAPOGFX3D_HOT_SMOOTH(BlendMode::NONE, T, OUT)     \
  SHAPOGFX3D_HOT_INST(BlendMode::NONE, T, true, OUT) \
  SHAPOGFX3D_HOT_PAIR(BlendMode::ALPHA, T, OUT)      \
  SHAPOGFX3D_HOT_PAIR(BlendMode::ADD, T, OUT)
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_GRAY1
#define SHAPOGFX3D_HOT_ROW_GRAY1(OUT) SHAPOGFX3D_HOT_ROW(OUT, TexFmt::GRAY1)
#else
#define SHAPOGFX3D_HOT_ROW_GRAY1(OUT)
#endif
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_RGB444
#define SHAPOGFX3D_HOT_ROW_RGB444(OUT) SHAPOGFX3D_HOT_ROW(OUT, TexFmt::RGB444)
#else
#define SHAPOGFX3D_HOT_ROW_RGB444(OUT)
#endif
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_ARGB4444
#define SHAPOGFX3D_HOT_ROW_ARGB4444(OUT) \
  SHAPOGFX3D_HOT_ROW(OUT, TexFmt::ARGB4444)
#else
#define SHAPOGFX3D_HOT_ROW_ARGB4444(OUT)
#endif
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_RGB565_SWAPPED
#define SHAPOGFX3D_HOT_ROW_RGB565_SWAPPED(OUT) \
  SHAPOGFX3D_HOT_ROW(OUT, TexFmt::RGB565_SWAPPED)
#else
#define SHAPOGFX3D_HOT_ROW_RGB565_SWAPPED(OUT)
#endif
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_RGB565
#define SHAPOGFX3D_HOT_ROW_RGB565(OUT) SHAPOGFX3D_HOT_ROW(OUT, TexFmt::RGB565)
#else
#define SHAPOGFX3D_HOT_ROW_RGB565(OUT)
#endif
#define SHAPOGFX3D_HOT_TABLE(OUT)                                       \
  SHAPOGFX3D_HOT_ROW(OUT, TexFmt::NONE)                                 \
  SHAPOGFX3D_HOT_ROW_GRAY1(OUT)                                         \
  SHAPOGFX3D_HOT_ROW_RGB444(OUT)                                        \
  SHAPOGFX3D_HOT_ROW_ARGB4444(OUT)                                      \
  SHAPOGFX3D_HOT_ROW_RGB565_SWAPPED(OUT)                                \
  SHAPOGFX3D_HOT_ROW_RGB565(OUT)                                        \
  template SHAPOGFX3D_HOT_ATTR void fillLineT<OUT>(uint8_t *, int, int, \
                                                   uint32_t);
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
SHAPOGFX3D_HOT_TABLE(PixelFormat::RGB565_SWAPPED)
#endif
#if SHAPOGFX_FORMAT_RGB565
SHAPOGFX3D_HOT_TABLE(PixelFormat::RGB565)
#endif
#if SHAPOGFX_FORMAT_RGB444
SHAPOGFX3D_HOT_TABLE(PixelFormat::RGB444)
#endif
#endif  // SHAPOGFX3D_HOT_INSTANTIATE

// Rasterizer table for one output format, indexed by Triangle::rasterFn
// (texture format x blend mode x flat). Entries this configuration never
// selects are null and their function is not instantiated: rows of disabled
// texture formats (see texFmtOf()), the interpolated variants without
// SHAPOGFX3D_GOURAUD and the blending ones without SHAPOGFX3D_BLEND.
#if SHAPOGFX3D_GOURAUD
#define SHAPOGFX3D_RASTER_SMOOTH(B, T, OUT) rasterSpanT<B, T, false, OUT>
#else
#define SHAPOGFX3D_RASTER_SMOOTH(B, T, OUT) nullptr
#endif
#if SHAPOGFX3D_BLEND
#define SHAPOGFX3D_RASTER_PAIR(B, T, OUT) \
  SHAPOGFX3D_RASTER_SMOOTH(B, T, OUT), rasterSpanT<B, T, true, OUT>
#else
#define SHAPOGFX3D_RASTER_PAIR(B, T, OUT) nullptr, nullptr
#endif
#define SHAPOGFX3D_RASTER_ROW(OUT, T)                   \
  SHAPOGFX3D_RASTER_SMOOTH(BlendMode::NONE, T, OUT),    \
      rasterSpanT<BlendMode::NONE, T, true, OUT>,       \
      SHAPOGFX3D_RASTER_PAIR(BlendMode::ALPHA, T, OUT), \
      SHAPOGFX3D_RASTER_PAIR(BlendMode::ADD, T, OUT)
#define SHAPOGFX3D_RASTER_NULL_ROW \
  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
#if SHAPOGFX_FORMAT_GRAY1
#define SHAPOGFX3D_RASTER_ROW_GRAY1(OUT) \
  SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::GRAY1)
#else
#define SHAPOGFX3D_RASTER_ROW_GRAY1(OUT) SHAPOGFX3D_RASTER_NULL_ROW
#endif
#if SHAPOGFX_FORMAT_RGB444
#define SHAPOGFX3D_RASTER_ROW_RGB444(OUT) \
  SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::RGB444)
#else
#define SHAPOGFX3D_RASTER_ROW_RGB444(OUT) SHAPOGFX3D_RASTER_NULL_ROW
#endif
#if SHAPOGFX_FORMAT_ARGB4444
#define SHAPOGFX3D_RASTER_ROW_ARGB4444(OUT) \
  SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::ARGB4444)
#else
#define SHAPOGFX3D_RASTER_ROW_ARGB4444(OUT) SHAPOGFX3D_RASTER_NULL_ROW
#endif
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
#define SHAPOGFX3D_RASTER_ROW_RGB565_SWAPPED(OUT) \
  SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::RGB565_SWAPPED)
#else
#define SHAPOGFX3D_RASTER_ROW_RGB565_SWAPPED(OUT) SHAPOGFX3D_RASTER_NULL_ROW
#endif
#if SHAPOGFX_FORMAT_RGB565
#define SHAPOGFX3D_RASTER_ROW_RGB565(OUT) \
  SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::RGB565)
#else
#define SHAPOGFX3D_RASTER_ROW_RGB565(OUT) SHAPOGFX3D_RASTER_NULL_ROW
#endif
#if SHAPOGFX3D_TEXTURE
#define SHAPOGFX3D_RASTER_TABLE(OUT)                                         \
  {                                                                          \
    SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::NONE),                                \
        SHAPOGFX3D_RASTER_ROW_GRAY1(OUT), SHAPOGFX3D_RASTER_ROW_RGB444(OUT), \
        SHAPOGFX3D_RASTER_ROW_ARGB4444(OUT),                                 \
        SHAPOGFX3D_RASTER_ROW_RGB565_SWAPPED(OUT),                           \
        SHAPOGFX3D_RASTER_ROW_RGB565(OUT),                                   \
  }
#else
#define SHAPOGFX3D_RASTER_TABLE(OUT) \
  { SHAPOGFX3D_RASTER_ROW(OUT, TexFmt::NONE) }
#endif

static constexpr int RASTER_TABLE_SIZE = (int)TexFmt::COUNT * RASTER_PER_TEX;

#if SHAPOGFX_FORMAT_RGB565_SWAPPED
static const RasterFn RASTER_FNS_RGB565_SWAPPED[RASTER_TABLE_SIZE] =
    SHAPOGFX3D_RASTER_TABLE(PixelFormat::RGB565_SWAPPED);
#endif
#if SHAPOGFX_FORMAT_RGB565
static const RasterFn RASTER_FNS_RGB565[RASTER_TABLE_SIZE] =
    SHAPOGFX3D_RASTER_TABLE(PixelFormat::RGB565);
#endif
#if SHAPOGFX_FORMAT_RGB444
static const RasterFn RASTER_FNS_RGB444[RASTER_TABLE_SIZE] =
    SHAPOGFX3D_RASTER_TABLE(PixelFormat::RGB444);
#endif

// The rasterizers of an output format; nullptr where it cannot be drawn into
static inline const RasterFn *rasterTable(PixelFormat f) {
  switch (f) {
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case PixelFormat::RGB565_SWAPPED: return RASTER_FNS_RGB565_SWAPPED;
#endif
#if SHAPOGFX_FORMAT_RGB565
    case PixelFormat::RGB565: return RASTER_FNS_RGB565;
#endif
#if SHAPOGFX_FORMAT_RGB444
    case PixelFormat::RGB444: return RASTER_FNS_RGB444;
#endif
    default: return nullptr;
  }
}

#if SHAPOGFX3D_ATTR_SPAN
// The attributes of span sp on screen row yi, by the parts its record has
static SHAPOGFX3D_HOT_ATTR void spanAttrsOf(const Span &sp, int yi, int n,
                                            SpanColor &col, SpanTex &st) {
  const TriHead &h = *sp.tri;
  const int ox = sp.x0 - refColumn(h), oy = yi - h.yMin;
#if SHAPOGFX3D_TEXTURE
  if (h.flags & TriFlags::TEX) {
#if SHAPOGFX3D_GOURAUD
    if (!(h.flags & TriFlags::FLAT))
      return spanAttrs<true, true>(h, ox, oy, n, col, st);
#endif
    return spanAttrs<false, true>(h, ox, oy, n, col, st);
  }
#endif
#if SHAPOGFX3D_GOURAUD
  if (!(h.flags & TriFlags::FLAT))
    return spanAttrs<true, false>(h, ox, oy, n, col, st);
#endif
  spanAttrs<false, false>(h, ox, oy, n, col, st);
}
#endif  // SHAPOGFX3D_ATTR_SPAN

#if SHAPOGFX3D_SHADER
// Draw span sp with its shader. `args` is storage of the caller: whatever a
// shader left in it is overwritten.
static SHAPOGFX3D_HOT_ATTR void shadeSpan(const SpanShaderContext &sc,
                                          const Shader &shader, SpanArgs &args,
                                          PixelFormat format, int ctx,
                                          uint8_t *line, int x, const Span &sp,
                                          int yi) {
  const TriHead &h = *sp.tri;
  const int n = sp.x1 - sp.x0;
  SpanColor col;
  SpanTex st;
  spanAttrsOf(sp, yi, n, col, st);
  args.row = line;
  args.format = format;
  args.ctx = (uint8_t)ctx;
  args.blend = (BlendMode)((h.rasterFn % RASTER_PER_TEX) >> 1);
  args.alpha64 = h.alpha64;
  args.x = x;
  args.n = n;
  args.screenX = sp.x0;
  args.screenY = yi;
#if SHAPOGFX3D_GOURAUD
  args.r = col.r, args.g = col.g, args.b = col.b;
  args.dr = col.dr, args.dg = col.dg, args.db = col.db;
#else
  args.r = (int32_t)col.r << FIX_SHIFT;
  args.g = (int32_t)col.g << FIX_SHIFT;
  args.b = (int32_t)col.b << FIX_SHIFT;
  args.dr = args.dg = args.db = 0;
#endif
  args.u = args.v = args.du = args.dv = 0;
  args.texture = nullptr;
  args.log2w = args.log2h = 0;
#if SHAPOGFX3D_TEXTURE
  if (h.flags & TriFlags::TEX) {
#if SHAPOGFX3D_PERSPECTIVE == 2
    const bool depth = !(h.layer & LayerId::NO_DEPTH);
    const size_t ofs = (h.flags & TriFlags::FLAT) ? texPartOffset<false>(depth)
                                                  : texPartOffset<true>(depth);
    spanTexAffine(*(const PartTex *)((const uint8_t *)&h + ofs),
                  sp.x0 - refColumn(h),
                  yi - h.yMin, n, args.u, args.v, args.du, args.dv);
#else
    args.u = st.u, args.v = st.v, args.du = st.du, args.dv = st.dv;
#endif
    args.texture = st.tex;
    args.log2w = st.log2w;
    args.log2h = st.log2h;
  }
#endif
  args.z = args.dz = 0;
  if (!(h.layer & LayerId::NO_DEPTH)) {
    const PartZ &z = static_cast<const TriRec<true, false, false> &>(h);
#if SHAPOGFX3D_DEPTH_BITS == 16
    args.z = (int32_t)((uint32_t)depthAt(h, sp.x0, yi) << (Z_SHIFT - 15));
    args.dz = (int32_t)z.zdx * (1 << (Z_SHIFT - 15)) / (1 << z.zsh);
#elif SHAPOGFX3D_COMPACT_Z
    args.z = depthAt(h, sp.x0, yi);
    args.dz = (int32_t)((uint32_t)(int32_t)z.zdx << (z.z0 & 15));
#else
    args.z = depthAt(h, sp.x0, yi);
    args.dz = z.z.dx;
#endif
  }
  args.user = shader.user;
  shader.span(sc, args);
}

SHAPOGFX3D_HOT_ATTR void SpanShaderContext::drawStandard(
    const SpanArgs &args) const {
  if (args.n <= 0) return;
  const RasterFn *const table = args.format == format_
                                    ? (const RasterFn *)table_
                                    : rasterTable(args.format);
  if (!table) return;
  AttrSpan sp;
  sp.tri = nullptr;
  sp.a64 = args.alpha64 < 64 ? args.alpha64 : 64;
  SpanColor &col = sp.col;
  bool flat = true;
#if SHAPOGFX3D_GOURAUD
  col.r = args.r, col.g = args.g, col.b = args.b;
  col.dr = args.dr, col.dg = args.dg, col.db = args.db;
  flat = (args.dr | args.dg | args.db) == 0;
#else
  // One color per span: that of its first pixel
  col.setFlat((uint32_t)(args.r >> FIX_SHIFT) & 0xFFu,
              (uint32_t)(args.g >> FIX_SHIFT) & 0xFFu,
              (uint32_t)(args.b >> FIX_SHIFT) & 0xFFu);
#endif
  SpanTex &st = sp.st;
  const TexFmt tf = texFmtOf(args.texture);
  if (tf != TexFmt::NONE) {
    textureSizes(args.texture, st.log2w, st.log2h, st.log2s);
    st.tex = args.texture;
#if SHAPOGFX3D_PERSPECTIVE == 2
    st.uw = st.vw = st.iw = st.duw = st.dvw = st.diw = 0;
    st.affine = true;
#endif
    st.u = args.u, st.v = args.v, st.du = args.du, st.dv = args.dv;
  }
#if SHAPOGFX3D_BLEND
  // The alpha of a texture needs a blending rasterizer, as in triangleHeader()
  const BlendMode blend = args.blend == BlendMode::NONE && texFmtHasAlpha(tf)
                              ? BlendMode::ALPHA
                              : args.blend;
#else
  const BlendMode blend = BlendMode::NONE;
#endif
  table[(int)tf * RASTER_PER_TEX + (int)blend * 2 + (flat ? 1 : 0)](
      (uint8_t *)args.row, args.x, args.n, sp, args.screenY);
}
#endif  // SHAPOGFX3D_SHADER

// ---------------------------------------------------------------------------
// Fog and depth output of render()
//
// Both are functions of the distance along the view axis, which is not
// linear across a span (1 / distance is): they are evaluated exactly, by a
// division each, every spanStep() pixels and at the end of the span, and
// interpolated linearly in between.

#if SHAPOGFX3D_FOG || SHAPOGFX3D_DEPTH_OUTPUT
// NDC depth (8.24) of record h, whose layer has depth, at pixel (x, yi)
static inline int32_t depth824At(const TriHead &h, int x, int yi) {
#if SHAPOGFX3D_DEPTH_BITS == 16
  return depthAt(h, x, yi) * (1 << (Z_SHIFT - 15));
#else
  return depthAt(h, x, yi);
#endif
}

// Pixels between exact evaluations: 32, or more so that a span has at most
// 64 of them
static inline int spanStep(int n) {
  int s = 32;
  while (n > s * 64) s <<= 1;
  return s;
}
static constexpr int SPAN_POINTS_MAX = 66;
#endif

#if SHAPOGFX3D_DEPTH_OUTPUT
// The depth of an opaque span [x0, x1) of record h on row yi into row
// (indexed by screen x) as DepthQ q gives it
static SHAPOGFX3D_HOT_ATTR void writeDepthSpan(uint16_t *row, int x0, int x1,
                                               const TriHead &h, int yi,
                                               const DepthQ &q) {
  const int step = spanStep(x1 - x0);
  int32_t vS = (int32_t)depthQEval(q, depth824At(h, x0, yi), 0xFFFE);
  for (int c = x0; c < x1; c += step) {
    const int e = std::min(c + step, x1);
    const int32_t vE = (int32_t)depthQEval(q, depth824At(h, e, yi), 0xFFFE);
    const int n = e - c;
    // 16.8, so that a step reaches the end of a chunk to a fraction
    int32_t acc = vS * 256 + 128;
    const int32_t d = (vE - vS) * 256 / n;
    for (int i = 0; i < n; i++) {
      row[c + i] = (uint16_t)(acc >> 8);
      acc += d;
    }
    vS = vE;
  }
}
#endif

#if SHAPOGFX3D_FOG
// Fog factors (0..4096) of a span [x0, x1) on row yi: at x0 + k step for
// k = 0 .. and at x1, so that pixel x0 + k step + i of the chunk is
// f[k] + (f[k + 1] - f[k]) i / (chunk length)
struct FogPoints {
  int step, count;  // count: chunks
  int16_t f[SPAN_POINTS_MAX];
  bool none, full;  // every factor 0, every factor 4096
};
static inline void fogPoints(const FogQ &fq, const TriHead &h, int x0, int x1,
                             int yi, FogPoints &fp) {
  fp.step = spanStep(x1 - x0);
  fp.count = (x1 - x0 + fp.step - 1) / fp.step;
  int32_t lo = 4096, hi = 0;
  for (int k = 0; k <= fp.count; k++) {
    const int x = k < fp.count ? x0 + k * fp.step : x1;
    const int32_t f = fogAt(fq, depth824At(h, x, yi));
    fp.f[k] = (int16_t)f;
    lo = std::min(lo, f);
    hi = std::max(hi, f);
  }
  fp.none = hi == 0;
  fp.full = lo == 4096;
}

// The fog color blended over n pixels of a drawn span, with the factor f0 at
// the first and f1 one past the last, times w64 / 64 (the opacity of a
// translucent span); ALPHA_TEX: times the alpha of an ARGB4444 texture,
// walked by `tex` alongside
template <PixelFormat OUT, bool ALPHA_TEX>
static SHAPOGFX3D_HOT_ATTR void fogRowT(uint8_t *line, int x, int n,
                                        int32_t f0, int32_t f1, uint32_t w64,
                                        uint32_t fog, void *tex) {
  using O = OutTraits<OUT>;
  (void)tex;
  typename O::Cursor cur;
  cur.init(line, x);
  // weight x 2^12 x 64, stepped per pixel
  int32_t acc = f0 * (int32_t)w64 + 2048;
  const int32_t d = (f1 - f0) * (int32_t)w64 / n;
  for (int i = 0; i < n; i++) {
    uint32_t a = (uint32_t)acc >> 12;
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_ARGB4444
    if constexpr (ALPHA_TEX) {
      uint32_t a4;
      static_cast<SoftTex<TexFmt::ARGB4444> *>(tex)->fetchNext(a4);
      a = (a * a4 * 273u + 2048u) >> 12;  // x a4 / 15
    }
#endif
    if (a) cur.write(a >= 64 ? fog : O::blend(cur.read(), fog, a));
    cur.next();
    acc += d;
  }
}
using FogRowFn = void (*)(uint8_t *, int, int, int32_t, int32_t, uint32_t,
                          uint32_t, void *);

// The fog pass over a drawn span: chunk by chunk
static SHAPOGFX3D_HOT_ATTR void fogSpanPass(FogRowFn fn, uint8_t *line,
                                            int px, const FogPoints &fp,
                                            int n, uint32_t w64, uint32_t fog,
                                            void *tex) {
  for (int k = 0; k < fp.count; k++) {
    const int c = k * fp.step;
    const int len = std::min(fp.step, n - c);
    fn(line, px + c, len, fp.f[k], fp.f[k + 1], w64, fog, tex);
  }
}

// Texture coordinates of a span, linear from its first pixel (for walking
// the alpha of its texture beside the rasterizer's own walk)
static inline void spanTexLinear(const TriHead &h, int ox, int oy, int n,
                                 const SpanTex &st, int32_t &u, int32_t &v,
                                 int32_t &du, int32_t &dv) {
#if SHAPOGFX3D_PERSPECTIVE == 2
  (void)st;
  const bool depth = !(h.layer & LayerId::NO_DEPTH);
  const size_t ofs = (h.flags & TriFlags::FLAT) ? texPartOffset<false>(depth)
                                                : texPartOffset<true>(depth);
  spanTexAffine(*(const PartTex *)((const uint8_t *)&h + ofs), ox, oy, n, u,
                v, du, dv);
#else
  (void)h, (void)ox, (void)oy, (void)n;
  u = st.u, v = st.v, du = st.du, dv = st.dv;
#endif
}

// A channel (8.16) blended towards the fog's (0..255) by f (0..4096), or
// for additive blending (fogC < 0) faded by it
static inline int32_t fogChannel(int32_t c, int32_t fogC, int32_t f) {
  if (fogC < 0) return (int32_t)(((int64_t)c * (4096 - f)) >> 12);
  return c + (int32_t)((((int64_t)fogC << FIX_SHIFT) - c) * f >> 12);
}

// The colors of an untextured span (or of an additive one) with the fog in
// them, chunk by chunk: the rasterizer draws the fog, no pass follows
static SHAPOGFX3D_HOT_ATTR void drawFoggedColors(
    const RasterFn *table, uint8_t *line, int px, const Span &sp, int yi,
    const FogPoints &fp, uint32_t fogColor, bool add) {
  const TriHead &h = *sp.tri;
  const int n = sp.x1 - sp.x0;
  AttrSpan as;
  as.tri = nullptr;
  as.a64 = h.alpha64;
  spanAttrsOf(sp, yi, n, as.col, as.st);
  const int32_t fr = add ? -1 : (int32_t)gfx2d::colorR(fogColor);
  const int32_t fg = add ? -1 : (int32_t)gfx2d::colorG(fogColor);
  const int32_t fb = add ? -1 : (int32_t)gfx2d::colorB(fogColor);
  const int base = h.rasterFn & ~1;
  const bool textured = (h.flags & TriFlags::TEX) != 0;
#if SHAPOGFX3D_GOURAUD
  const SpanColor c0 = as.col;
  // A textured (additive) span is drawn whole, with the factors of its
  // ends: its walker cannot start in the middle
  const int chunks = textured ? 1 : fp.count;
  for (int k = 0; k < chunks; k++) {
    const int c = k * fp.step;
    const int len = textured ? n : std::min(fp.step, n - c);
    const int32_t fS = fp.f[k], fE = textured ? fp.f[fp.count] : fp.f[k + 1];
    auto at = [&](int32_t v, int32_t dv, int i) { return v + dv * i; };
    const int32_t r0 = fogChannel(at(c0.r, c0.dr, c), fr, fS);
    const int32_t g0 = fogChannel(at(c0.g, c0.dg, c), fg, fS);
    const int32_t b0 = fogChannel(at(c0.b, c0.db, c), fb, fS);
    const int32_t r1 = fogChannel(at(c0.r, c0.dr, c + len), fr, fE);
    const int32_t g1 = fogChannel(at(c0.g, c0.dg, c + len), fg, fE);
    const int32_t b1 = fogChannel(at(c0.b, c0.db, c + len), fb, fE);
    as.col.r = r0, as.col.g = g0, as.col.b = b0;
    as.col.dr = (r1 - r0) / len;
    as.col.dg = (g1 - g0) / len;
    as.col.db = (b1 - b0) / len;
    const bool flat = (as.col.dr | as.col.dg | as.col.db) == 0;
    table[base | (flat ? 1 : 0)](line, px + c, len, as, yi);
  }
#else
  // One color per span: the fog at its middle
  const int32_t f = (fp.f[0] + fp.f[fp.count]) >> 1;
  as.col.r = (uint32_t)(fogChannel((int32_t)as.col.r << FIX_SHIFT, fr, f) >> FIX_SHIFT);
  as.col.g = (uint32_t)(fogChannel((int32_t)as.col.g << FIX_SHIFT, fg, f) >> FIX_SHIFT);
  as.col.b = (uint32_t)(fogChannel((int32_t)as.col.b << FIX_SHIFT, fb, f) >> FIX_SHIFT);
  (void)textured;
  table[base | 1](line, px, n, as, yi);
#endif
}
#endif  // SHAPOGFX3D_FOG

// Merge two ascending lists (links are stored in the entries)
static SHAPOGFX3D_HOT_ATTR uint16_t mergeLists(uint16_t *link, uint16_t a,
                                               uint16_t b) {
  uint16_t head = NONE;
  uint16_t *pp = &head;
  while (a != NONE && b != NONE) {
    if (a < b) {
      *pp = a;
      pp = &link[a];
      a = link[a];
    } else {
      *pp = b;
      pp = &link[b];
      b = link[b];
    }
  }
  *pp = (a != NONE) ? a : b;
  return head;
}

SHAPOGFX3D_HOT_ATTR void Graphics3D::render(int16_t x, int16_t y, int16_t w,
                                            int16_t h, const Surface &dst,
                                            int16_t dstX, int16_t dstY) {
  render(0, x, y, w, h, dst, dstX, dstY, nullptr);
}

// Everything render() changes is in its context, so calls with different
// contexts may run at the same time (the rest of the renderer is only read).
SHAPOGFX3D_HOT_ATTR void Graphics3D::render(int ctx, int16_t x, int16_t y,
                                            int16_t w, int16_t h,
                                            const Surface &dst, int16_t dstX,
                                            int16_t dstY,
                                            const DepthOutput *depth) {
  if (!recBase_ || ctx < 0 || ctx >= contextCount_) return;
  // Without beginRender() for this scene the links are unplaced (or placed
  // for fewer primitives): draw nothing rather than write through them
  if (linkedCount_ != triCount_) return;
#if !SHAPOGFX3D_DEPTH_OUTPUT
  depth = nullptr;
#endif
  if (depth && (!depth->pixels || depth->rows <= 0)) depth = nullptr;
  RenderContext &rc = contexts_[ctx];
  const int cap = spanCapacity_;

  // Output format (none: depth only)
  const bool color = dst.pixels != nullptr;
  const RasterFn *const table = color ? rasterTable(dst.format) : nullptr;
  FillFn fillFn = nullptr;
#if SHAPOGFX3D_FOG
  FogRowFn fogFn = nullptr, fogAlphaFn = nullptr;
#define SHAPOGFX3D_FOG_FNS(F)            \
  fogFn = fogRowT<F, false>;             \
  fogAlphaFn = fogRowT<F, true>;
#else
#define SHAPOGFX3D_FOG_FNS(F)
#endif
  if (color) {
    if (!table) return;
    switch (dst.format) {
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
      case PixelFormat::RGB565_SWAPPED:
        fillFn = fillLineT<PixelFormat::RGB565_SWAPPED>;
        SHAPOGFX3D_FOG_FNS(PixelFormat::RGB565_SWAPPED)
        break;
#endif
#if SHAPOGFX_FORMAT_RGB565
      case PixelFormat::RGB565:
        fillFn = fillLineT<PixelFormat::RGB565>;
        SHAPOGFX3D_FOG_FNS(PixelFormat::RGB565)
        break;
#endif
#if SHAPOGFX_FORMAT_RGB444
      case PixelFormat::RGB444:
        fillFn = fillLineT<PixelFormat::RGB444>;
        SHAPOGFX3D_FOG_FNS(PixelFormat::RGB444)
        break;
#endif
      default: return;
    }
  }
#undef SHAPOGFX3D_FOG_FNS
  const uint32_t clearNative =
      color ? gfx2d::colorToNative(dst.format, clearColor8_) : 0;

  // Clip the region to the destination
  int rx = x, ry = y, rw = w, rh = h, dx = dstX, dy = dstY;
  if (color) {
    if (dx < 0) {
      rx -= dx;
      rw += dx;
      dx = 0;
    }
    if (dy < 0) {
      ry -= dy;
      rh += dy;
      dy = 0;
    }
    if (dx + rw > dst.width) rw = dst.width - dx;
    if (dy + rh > dst.height) rh = dst.height - dy;
  }
  if (rw <= 0) return;

  // ... and to the screen. Rows [cy0, cy1) take color, [zy0, zy1) depth.
  const int rx0 = std::max(rx, 0);
  const int rx1 = std::min(rx + rw, (int)screenW_);
  if (rx0 >= rx1) return;
  int cy0 = 0, cy1 = 0;
  if (color && rh > 0) {
    cy0 = std::max(ry, 0);
    cy1 = std::min(ry + rh, (int)screenH_);
  }
  int zy0 = 0, zy1 = 0;
  [[maybe_unused]] DepthQ depthQ = {};
  if (depth) {
    zy0 = std::max((int)depth->y, 0);
    zy1 = std::min((int)depth->y + depth->rows, (int)screenH_);
#if SHAPOGFX3D_DEPTH_OUTPUT
    depthQ = makeDepthQ(proj_, depth->scale);
#endif
  }
  const bool anyColor = cy0 < cy1, anyDepth = zy0 < zy1;
  if (!anyColor && !anyDepth) return;
  const int y0 = !anyDepth ? cy0 : (!anyColor ? zy0 : std::min(cy0, zy0));
  const int y1 = !anyDepth ? cy1 : (!anyColor ? zy1 : std::max(cy1, zy1));
  const TriEntry *const ent = entries_;
  uint16_t *const link = rc.link;
  uint16_t *const bucketHead = rc.bucketHead, *const bucketTail = rc.bucketTail;
  const uint8_t *const base = recBase_;
  const unsigned shift = recShift_;

  arch::RenderState archState;  // e.g. the RP2 interpolator the caller uses
  archState.begin();

  // For each scanline of the region, build the list of triangles that start
  // intersecting at that line (linked by entry position)
  for (int i = y0; i < y1; i++) bucketHead[i] = bucketTail[i] = NONE;
  const int16_t *const yr = yRange_;
  for (int p = 0; p < triCount_; p++) {
    const int yMin = yr[2 * p], yMax = yr[2 * p + 1];
    if (yMax < y0 || yMin >= y1) continue;
    int line = std::max(yMin, y0);
    link[p] = NONE;
    if (bucketTail[line] != NONE) {
      link[bucketTail[line]] = (uint16_t)p;
    } else {
      bucketHead[line] = (uint16_t)p;
    }
    bucketTail[line] = (uint16_t)p;
  }

#if SHAPOGFX3D_SHADER
  SpanShaderContext shaderCtx;
  shaderCtx.format_ = dst.format;
  shaderCtx.table_ = table;
  SpanArgs shaderArgs;
#endif
#if SHAPOGFX3D_FOG
  const bool fogOn = fogOn_ && color;
  const FogQ &fq = fogQ_;
  const uint32_t fogNative =
      color ? gfx2d::colorToNative(dst.format, fq.color) : 0;
  // (the cursors of fogRowT() write native pixels but blend in 5/6/5)
  const uint32_t fogBlend =
      color ? (dst.format == PixelFormat::RGB444
                   ? gfx2d::makeRgb444(gfx2d::colorR(fq.color) >> 4,
                                       gfx2d::colorG(fq.color) >> 4,
                                       gfx2d::colorB(fq.color) >> 4)
                   : gfx2d::makeRgb565(gfx2d::colorR(fq.color) >> 3,
                                       gfx2d::colorG(fq.color) >> 2,
                                       gfx2d::colorB(fq.color) >> 3))
            : 0;
#endif
  auto draw = [&](uint8_t *line, int px, const Span &sp, int yi) {
#if SHAPOGFX3D_FOG
    if (fogOn && !(sp.lay & LayerId::NO_DEPTH)) {
      const TriHead &t = *sp.tri;
      const int n = sp.x1 - sp.x0;
      FogPoints fp;
      fogPoints(fq, t, sp.x0, sp.x1, yi, fp);
      if (!fp.none) {
        const BlendMode blend = (BlendMode)((t.rasterFn % RASTER_PER_TEX) >> 1);
        const bool add = blend == BlendMode::ADD;
        const bool textured = (t.flags & TriFlags::TEX) != 0;
        const bool texAlpha = textured && texFmtHasAlpha((TexFmt)(
                                              t.rasterFn / RASTER_PER_TEX));
#if SHAPOGFX3D_SHADER
        if (const int s = t.shader) {
          shadeSpan(shaderCtx, *shaders_[s - 1], shaderArgs, dst.format, ctx,
                    line, px, sp, yi);
          if (!add && !(shaders_[s - 1]->flags & ShaderFlags::NO_FOG)) {
            fogSpanPass(fogFn, line, px, fp, n,
                        blend == BlendMode::ALPHA ? t.alpha64 : 64u,
                        fogBlend, nullptr);
          }
          return;
        }
#endif
        if (fp.full && !add && !texAlpha) {
          // Lost in the fog: its color whatever the primitive's
          if (blend == BlendMode::NONE) {
            fillFn(line, px, n, fogNative);
          } else {
            fogSpanPass(fogFn, line, px, fp, n, t.alpha64, fogBlend, nullptr);
          }
          return;
        }
        if (!textured || add) {
          drawFoggedColors(table, line, px, sp, yi, fp, fq.color, add);
          return;
        }
        table[t.rasterFn](line, px, n, sp, yi);
#if SHAPOGFX3D_TEXTURE && SHAPOGFX_FORMAT_ARGB4444
        if (texAlpha) {
          SpanColor col;
          SpanTex st;
          spanAttrsOf(sp, yi, n, col, st);
          int32_t u, v, du, dv;
          spanTexLinear(t, sp.x0 - refColumn(t), yi - t.yMin, n, st, u, v,
                        du, dv);
          SoftTex<TexFmt::ARGB4444> tx;
          tx.init(*st.tex, st.log2w, st.log2h, u, v, du, dv);
          fogSpanPass(fogAlphaFn, line, px, fp, n, t.alpha64, fogBlend, &tx);
          return;
        }
#endif
        fogSpanPass(fogFn, line, px, fp, n,
                    blend == BlendMode::ALPHA ? t.alpha64 : 64u, fogBlend,
                    nullptr);
        return;
      }
    }
#endif
#if SHAPOGFX3D_SHADER
    if (const int h = sp.tri->shader) {
      shadeSpan(shaderCtx, *shaders_[h - 1], shaderArgs, dst.format, ctx, line,
                px, sp, yi);
      return;
    }
#endif
    table[sp.tri->rasterFn](line, px, sp.x1 - sp.x0, sp, yi);
  };

  uint16_t active = NONE;  // triangles intersecting the current line (by entry)
  for (int yi = y0; yi < y1; yi++) {
    active = mergeLists(link, active, bucketHead[yi]);
    const bool rowColor = yi >= cy0 && yi < cy1;

    // Clear the span lists (per scanline)
    rc.count = 0;
    rc.opaque = nullptr;
    rc.transHead = rc.transTail = nullptr;
    for (int g = std::max((rx0 >> HINT_SHIFT) - HINT_REACH, 0);
         (g << HINT_SHIFT) < rx1; g++) {
      rc.hint[g] = nullptr;
    }
#if SHAPOGFX3D_BLEND
    Span *pending = nullptr, **pendingTail = &pending;
#endif

    uint16_t *pp = &active;
    while (*pp != NONE) {
      const uint16_t p = *pp;
      const TriHead &t = *recOf(base, shift, ent[p]);
      if (yi > t.yMax) {
        *pp = link[p];  // passed: remove from the active list
        continue;
      }
      Span sp;
      if (makeSpan(t, yi, rx0, rx1, sp)) {
#if SHAPOGFX3D_BLEND
        if (t.flags & TriFlags::OPAQUE) {
          insertOpaque(rc, cap, sp, yi);
        } else if (!rowColor) {
          // a depth-only row: translucent spans have no depth
        } else if (Span *n = allocSpan(rc, cap)) {
          // inserted once the opaque spans of the row are final
          *n = sp;
          n->next = nullptr;
          *pendingTail = n;
          pendingTail = &n->next;
        }
#else
        insertOpaque(rc, cap, sp, yi);  // every primitive is opaque
#endif
      }
      pp = &link[p];
    }
#if SHAPOGFX3D_BLEND
    if (pending) insertPending(rc, cap, pending, rx0, rx1, yi);
#endif
    if (rc.count > rc.peak) rc.peak = rc.count;

#if SHAPOGFX3D_DEPTH_OUTPUT
    if (yi >= zy0 && yi < zy1) {
      // Depth of the opaque spans, 0xFFFF in the gaps
      uint16_t *zrow = depth->pixels +
                       (ptrdiff_t)(yi - depth->y) * depth->stride - depth->x;
      int cursor = rx0;
      for (const Span *e = rc.opaque; e; e = e->next) {
        if (e->x0 > cursor) {
          std::fill(zrow + cursor, zrow + e->x0, (uint16_t)0xFFFF);
        }
        if (e->lay & LayerId::NO_DEPTH) {
          std::fill(zrow + e->x0, zrow + e->x1, (uint16_t)0xFFFF);
        } else {
          writeDepthSpan(zrow, e->x0, e->x1, *e->tri, yi, depthQ);
        }
        cursor = e->x1;
      }
      if (cursor < rx1) std::fill(zrow + cursor, zrow + rx1, (uint16_t)0xFFFF);
    }
#endif
    if (!rowColor) continue;

    // Draw the opaque spans (ascending x) and the background in the gaps,
    // then composite the translucent spans on top
    uint8_t *line = dst.linePtr(dy + (yi - ry));
    const int xBase = dx - rx;  // screen x -> dst x
    int cursor = rx0;
    for (const Span *e = rc.opaque; e; e = e->next) {
      if (clearEnabled_ && e->x0 > cursor) {
        fillFn(line, xBase + cursor, e->x0 - cursor, clearNative);
      }
      draw(line, xBase + e->x0, *e, yi);
      cursor = e->x1;
    }
    if (clearEnabled_ && cursor < rx1) {
      fillFn(line, xBase + cursor, rx1 - cursor, clearNative);
    }
#if SHAPOGFX3D_BLEND
    for (const Span *e = rc.transHead; e; e = e->next) {
      draw(line, xBase + e->x0, *e, yi);
    }
#endif
  }

  archState.end();
}

// ---------------------------------------------------------------------------
// Statistics

size_t Graphics3D::primitiveBytes(bool depth, bool smooth,
                                  bool textured) const {
#if !SHAPOGFX3D_GOURAUD
  smooth = false;
#endif
#if !SHAPOGFX3D_TEXTURE
  textured = false;
#endif
  const size_t unit = (size_t)1 << recShift_;
  const size_t rec = TRI_REC_SIZE[recIndex(depth, smooth, textured)];
  return ((rec + unit - 1) & ~(unit - 1)) + (size_t)entryBytes_;
}

Stats Graphics3D::getStats() const {
  Stats st;
  st.arenaSize = arenaSize_;
  st.triBytes =
      (size_t)(recEnd_ - recTop_) + (size_t)triCount_ * (size_t)entryBytes_;
  st.triBytesTotal = (size_t)(recEnd_ - recBase_);
  // Spans: the peak of the busiest context, the drops of all of them
  int peak = 0, dropped = 0;
  size_t spanBytes = 0;
  for (int c = 0; c < contextCount_; c++) {
    peak = std::max(peak, contexts_[c].peak);
    dropped += contexts_[c].dropped;
    spanBytes += (size_t)contexts_[c].peak * sizeof(Span);
  }
  st.arenaUsed = arenaFixed_ + st.triBytes + spanBytes;
  st.triCount = triCount_;
  st.triDropped = triDropped_;
  st.layerCount = layerCount_;
  st.layersDropped = layersDropped_;
  st.spanCapacity = spanCapacity_;
  st.spanPeak = peak;
  st.spanDropped = dropped;
  st.badIndices = badIndices_;
  st.nodesDropped = nodesDropped_;
  st.shadersDropped = shadersDropped_;
  st.depthMapTriangles = depthMapTris_;
  return st;
}

}  // namespace shapoco::gfx3d
