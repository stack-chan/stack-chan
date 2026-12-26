#ifndef SHAPOGFX3D_GFX3D_HPP
#define SHAPOGFX3D_GFX3D_HPP

#include <cstddef>
#include <cstdint>

#include "shapoco/gfx2d/gfx2d.hpp"
#include "shapoco/gfx2d/strip_queue.hpp"
#include "shapoco/gfx3d/math3d.hpp"

namespace shapoco::gfx3d {

// Shared with shapoco::gfx2d.
using gfx2d::BlendMode;
using gfx2d::PixelFormat;
using gfx2d::Surface;
using gfx2d::Texture;

// ---------------------------------------------------------------------------
// Data structures
//
// Room for later features: the model structures (Material, Primitive, Mesh,
// Node, Scene) are meant to grow (skinning, keyframe animation, morph targets,
// more material parameters). Generated headers initialize them by position,
// so from MODEL_FORMAT_VERSION 1 on members are only appended, a header
// generated before a member leaves it zero, and zero means "not used" for
// every appended member. The members marked reserved sit where padding was;
// they cost nothing, gltf2cpp writes them as 0 and the renderer ignores them.
//
// MODEL_FORMAT_VERSION counts the members added this way; a generated header
// static_asserts on the version it needs, so old library code refuses new
// data at compile time rather than misreading it.
constexpr uint16_t MODEL_FORMAT_VERSION = 4;  // 2: Material::shader
                                              // 3: Material::normalMap,
                                              //    VertexBuffer::tangents
                                              // 4: VertexBuffer::weights,
                                              //    Node::skin

struct Vertex {
  vec3f position;
  vec3f normal;
  vec2f uv;            // unused when environment mapping is enabled
  gfx2d::Color color;  // ARGB8888; used when MaterialFlags::VERTEX_COLOR is set
                       // (alpha ignored)
};

constexpr gfx2d::Color VERTEX_WHITE = 0xFFFFFFFFu;

// Compact vertex (16 bytes instead of the 36 of Vertex) for models kept in
// flash. A VertexBuffer holds either form; a packed vertex is decoded once per
// vertex, which the vertex cache makes negligible.
//
//   position  integers scaled by VertexBuffer::scale and offset by
//             VertexBuffer::bias, so the resolution is 1/65534 of the model's
//             extent along each axis
//   uv        1/1024 texel-space units (range -32..32)
//   normal    1/127 units; the decoded vector is unit length to about 1%,
//             which is well below the resolution of the output formats
//   color     R, G, B (the alpha of Vertex::color is ignored anyway)
struct PackedVertex {
  int16_t position[3];
  int16_t uv[2];
  int8_t normal[3];
  uint8_t color[3];
};
static_assert(sizeof(PackedVertex) == 16, "PackedVertex must stay 16 bytes");

constexpr float PACKED_UV_SCALE = 1.0f / 1024.0f;
constexpr float PACKED_NORMAL_SCALE = 1.0f / 127.0f;

// Vertices of a primitive, in either form. `scale` and `bias` apply to packed
// positions only; the remaining members may be left at their defaults for a
// buffer of plain `Vertex` (`VertexBuffer vb = {count, vertices};`).
// A vertex in fixed point: what the fixed-point vertex stage
// (SHAPOGFX3D_FIXED_POINT) takes as it is, with no conversion at all. The
// float stage converts it, so a scene may use this form on every target.
// For an application that already computes its geometry in integers.
struct FixedVertex {
  int32_t position[3];  // model units, 16.16
  int16_t normal[3];    // Q15 (unit length)
  int16_t uv[2];        // 1/1024 texel-space units (range -32..32)
  gfx2d::Color color;   // ARGB8888, used with MaterialFlags::VERTEX_COLOR
};

// The tangent of a vertex, for normal maps (Material::normalMap): the
// direction in which the texture's u grows, in model space and 1/127 units
// like PackedVertex::normal, and its handedness w, +127 or -127: the
// bitangent, where v shrinks (up in the picture), is cross(normal, xyz) * w.
// As glTF's TANGENT attribute.
struct PackedTangent {
  int8_t xyz[3];
  int8_t w;
};
static_assert(sizeof(PackedTangent) == 4, "PackedTangent must stay 4 bytes");

// The joints that move a vertex of a skinned mesh, and how much each does
// (glTF's JOINTS_0 and WEIGHTS_0, at most four): indices into the joint
// matrices given to Graphics3D::setSkin(), and weights out of 255 that add up
// to 255, the largest first; the unused ones are 0 and follow the others.
struct SkinVertex {
  uint8_t joints[4];
  uint8_t weights[4];
};
static_assert(sizeof(SkinVertex) == 8, "SkinVertex must stay 8 bytes");

struct VertexBuffer {
  uint16_t vertexCount;
  const Vertex *vertices;                // nullptr: the buffer is packed
  const PackedVertex *packed = nullptr;  // used when `vertices` is nullptr
  const FixedVertex *fixed = nullptr;    // used when both above are nullptr
  vec3f scale = {1, 1, 1};               // packed position scale
  vec3f bias = {0, 0, 0};                // packed position offset
  // One per vertex, or nullptr. The renderer does not read them: they are
  // for vertex shaders (VertexShaderContext::tangent())
  const PackedTangent *tangents = nullptr;
  // One per vertex, or nullptr: the buffer is skinned, and putPrimitive()
  // moves its vertices by the joint matrices of Graphics3D::setSkin()
  // (SHAPOGFX3D_SKIN). Without them it is drawn as stored (the bind pose).
  const SkinVertex *weights = nullptr;
};

namespace MaterialFlags {
constexpr uint32_t TEXTURE = 1u << 0;  // enable texture mapping
constexpr uint32_t ENV_MAP =
    1u << 1;  // use the texture as an environment map: a world-space map of
              // every direction (equirectangular: the zenith is the top edge,
              // see envMapUV() in math3d.hpp) that the surface mirrors;
              // Vertex::uv is ignored. The renderer must know the world's
              // axes: Graphics3D::setEnvironmentMapAxes()
constexpr uint32_t DOUBLE_SIDED =
    1u << 2;  // draw both sides (disable back-face culling)
constexpr uint32_t VERTEX_COLOR =
    1u << 3;  // multiply the lit color by Vertex::color
}  // namespace MaterialFlags

// Textures may be in any enabled pixel format; width and height must be powers
// of two. A texture in ARGB4444 makes the material translucent: its alpha is
// multiplied into the material opacity per pixel.
//
// Texturing and translucency can be compiled out of the renderer
// (SHAPOGFX3D_TEXTURE, SHAPOGFX3D_BLEND); the corresponding members are then
// ignored at run time, exactly like a surface in a disabled pixel format.
//
// `shader` replaces the vertex stage and / or the rasterizer for this
// material with functions of the application (shader.hpp); ignored unless the
// library is built with SHAPOGFX3D_SHADER=1.
struct Shader;
struct Material {
  colorf diffuse;          // diffuse color (a is used as opacity)
  colorf ambient;          // ambient color
  const Texture *texture;  // texture (may be nullptr when unused)
  BlendMode blendMode;
  // Reserved, in what was padding (0 today, ignored by the renderer):
  uint8_t alphaCutoff;  // alpha test threshold of a MASK material; 0: none
  uint8_t wrap;         // texture wrap / sampling modes; 0: repeat
  uint8_t shininess;    // specular exponent; 0: no specular term
  uint32_t flags;       // combination of MaterialFlags
  const Shader *shader = nullptr;  // custom shader (shader.hpp); may be nullptr
  // Tangent-space normal map (glTF's normalTexture: x along the tangent, y
  // along the bitangent, z out of the surface, each -1..1 as 0..255), or
  // nullptr. The renderer does not read it: it is for custom shaders, with
  // the tangents of the vertex buffer.
  const Texture *normalMap = nullptr;
};

// Triangles are lit, textured and back-face culled. Points and lines are
// unlit (diffuse x vertex color), 1 pixel wide (points: pointSize()), never
// culled, and clipped against the near plane. They take part in the depth
// resolution like any other span, so lines hidden by nearer surfaces disappear.
enum class PrimitiveType : uint8_t {
  TRIANGLES,
  TRIANGLE_STRIP,
  TRIANGLE_FAN,
  POINTS,
  LINES,       // pairs of indices
  LINE_STRIP,  // consecutive indices
  LINE_LOOP,   // like LINE_STRIP, closed back to the first vertex
};

struct Primitive {
  PrimitiveType type;
  uint8_t flags;  // reserved for per-primitive options (culling, depth, ...);
                  // 0 today, in what was padding
  uint16_t indexCount;
  const VertexBuffer *vertexBuffer;
  const uint16_t *indices;
  const Material
      *material;  // nullptr: use the material set by Graphics3D::setMaterial()
};

// ---------------------------------------------------------------------------
// Statistics

struct Stats {
  size_t arenaSize;  // size of the arena passed to init()
  size_t arenaUsed;  // bytes actually used in the last frame (fixed part +
                     // triangles + span peak)
  size_t triBytes;   // bytes of the triangle buffer holding the current scene
                     // (records plus their entries: record offset, a
                     // scanline link per render context and the row range)
  size_t triBytesTotal;  // bytes available for the triangle buffer. Records
                         // vary in size, so this is a byte budget rather than
                         // a triangle count.
  int triCount;          // triangles in the current scene (after culling)
  int triDropped;  // triangles dropped because the buffer overflowed (reset by
                   // beginScene())
  int layerCount;  // layers used by the current scene (reset by beginScene())
  int layersDropped;  // beginLayer() calls ignored because there was no free
                      // layer (reset by beginScene())
  int spanCapacity;   // capacity of the span pool (of each render context)
  int spanPeak;     // maximum number of spans used on a single scanline, in the
                    // busiest render context (reset by beginRender())
  int spanDropped;  // spans dropped because a pool overflowed, all contexts
                    // together (reset by beginRender())
  int badIndices;  // out-of-range index references; the primitives using them
                   // are dropped (reset by beginScene())
  int nodesDropped;  // nodes skipped because the state stack was full (reset by
                     // beginScene())
  int shadersDropped;  // primitives whose span shader was ignored because the
                       // scene uses SPAN_SHADER_MAX others (shader.hpp; reset
                       // by beginScene())
  int depthMapTriangles;  // triangles drawn into the depth map
                          // (SHAPOGFX3D_DEPTH_MAP; reset by beginScene())
};

// ---------------------------------------------------------------------------
// Static scene description (typically generated by bin/gltf2cpp as const data)

struct Mesh {
  const Primitive *primitives;  // each primitive carries its own material
  uint16_t primitiveCount;
  uint16_t flags;  // reserved (morph targets, bounds, ...); 0 today, fills
                   // the padding
};

// A node's transform before composition (glTF's translation / rotation /
// scale; transform = T * R * S), for a later keyframe animation to change one
// component of. gltf2cpp emits it for nodes given as TRS, nullptr for nodes
// given as a matrix. The renderer reads Node::transform only.
struct NodeTRS {
  vec3f translation;
  float rotation[4];  // unit quaternion x, y, z, w
  vec3f scale;
};

// The skeleton of a skinned mesh (glTF's skin): its joints, in the order of
// SkinVertex::joints, as indices into Scene::nodes, and for each the inverse
// of its world transform in the bind pose (nullptr: identity). gfx3d/rig.hpp
// turns them into the joint matrices of Graphics3D::setSkin().
struct Skin {
  const uint16_t *joints;
  const mat4f *inverseBind;
  uint16_t jointCount;
  uint16_t flags;  // reserved; 0
};

struct Node {
  const char *name;             // may be nullptr
  mat4f transform;              // local transform relative to the parent
  const Mesh *mesh;             // may be nullptr
  const Node *const *children;  // may be nullptr when childCount == 0
  uint16_t childCount;
  uint16_t flags;         // reserved (hidden, no culling, skin, ...); 0 today,
                          // fills the padding
  const NodeTRS *trs;     // what an animation starts from (gfx3d/rig.hpp);
                          // may be nullptr
  // The skeleton of the node's mesh (gfx3d/rig.hpp), or nullptr. As in glTF
  // the node's own transform does not apply to a skinned mesh: its joints
  // place it.
  const Skin *skin = nullptr;
};

struct Scene {
  const Node *const *roots;
  uint16_t rootCount;
  // Every node of the model in the order of the source file (glTF node
  // indices), the order an animation channel or a skin refers to. Reserved
  // for them; nullptr / 0 when not available (nodeCount fills the padding).
  uint16_t nodeCount;
  const Node *const *nodes;
};

// Optional per-node hook for putNode()/putScene(): may modify the local
// transform (e.g. to animate a part) or return false to skip the node and its
// children. No allocation; the visitor is only called during traversal.
class NodeVisitor {
 public:
  virtual ~NodeVisitor() = default;
  virtual bool onNode(const Node &node, mat4f &local) {
    (void)node, (void)local;
    return true;
  }
};

// ---------------------------------------------------------------------------
// Layers
//
// A layer is a range of the scene that is depth-sorted on its own. Layers are
// opened with beginLayer() and every layer is drawn in front of the layers
// opened before it, which the application guarantees by building the scene
// back to front; within a layer the usual depth resolution applies. The scene
// of an application that never calls beginLayer() is a single layer and
// behaves exactly as before.
namespace LayerFlags {
// The layer carries no depth: its primitives are drawn in the order they were
// added (the later one wins), and their records hold no depth plane, which
// makes them 12 bytes smaller (8 with SHAPOGFX3D_DEPTH_BITS=16). Use it for
// geometry that is already ordered
// back to front, such as a background.
constexpr uint32_t NO_DEPTH = 1u << 0;
}  // namespace LayerFlags

// ---------------------------------------------------------------------------
// Fog (SHAPOGFX3D_FOG)
//
// Primitives are blended towards the fog color by their distance d along the
// view axis (view-space -z, as OpenGL's eye-plane distance):
//   LINEAR  f = (d - start) / (end - start), limited to 0..1
//   EXP     f = 1 - exp(-density d)
//   EXP2    f = 1 - exp(-(density d)^2)
// Layers with LayerFlags::NO_DEPTH and the background are not fogged: set the
// clear color to the fog color.
enum class FogMode : uint8_t { NONE, LINEAR, EXP, EXP2 };

// ---------------------------------------------------------------------------
// Depth output of render() (SHAPOGFX3D_DEPTH_OUTPUT)
//
// The depth of the opaque primitives of each pixel, as the distance along the
// view axis (view-space -z) times `scale`, limited to 0..0xFFFE; 0xFFFF where
// no opaque primitive with depth covers the pixel (the background, layers
// with LayerFlags::NO_DEPTH, translucent primitives). Rows [y, y + rows) of
// the screen are written, in the columns of the region of the render() call;
// pixels[0] is screen pixel (x, y). Rows outside the region of the call are
// rendered for their depth alone (margins for a filter that reads the rows
// around a strip, see StreamConfig::depth).
struct DepthOutput {
  uint16_t *pixels = nullptr;
  int stride = 0;        // elements from one row to the next
  int16_t x = 0, y = 0;  // the screen position of pixels[0]
  int16_t rows = 0;
  float scale = 256.0f;  // output units per view-space unit
};

// Depth of field by the depth output: a post-process that blurs what lies
// away from the distance in focus. A coarse one, in two layers: the region
// and margin() rows above and below it are brought down to half the
// resolution (each pixel of it the first of 2 x 2, read from the even rows
// alone) and blurred there by a box of 2^size pixels each way (4, 8 or 16 pixels of the
// screen for size 1, 2, 3); each pixel is then blended from its own color
// towards the blurred one of the half-resolution pixel it lies in, by the
// weight of its depth d: aperture x (|d - focus| / d - zone), from 0 to 1
// (zone: the relative distance from the focus kept sharp). The far distance
// and pixels without depth (0xFFFF) get aperture x (1 - zone). Pixels of
// weight 0 are not written. The blur does not keep the colors of things in
// focus out of their blurred background (a halo), nor spread a blurred thing
// in front over what is in focus behind it.
struct DepthOfField {
  float focus = 10.0f;    // the distance in focus, in view-space units
  float aperture = 1.0f;  // how fast the blur grows away from it
  float zone = 0.0f;      // |d - focus| / d below which nothing is blurred
  float scale = 256.0f;   // DepthOutput::scale of the depth
  int size = 2;           // 1..3: the blur's box
  // The weight (0..64) by depth >> LUT_SHIFT, filled in by prepare() from
  // the fields above: call it after changing them
  static constexpr int LUT_SHIFT = 6, LUT_SIZE = 65536 >> LUT_SHIFT;
  uint8_t weights[LUT_SIZE] = {};
  void prepare();
  // Rows above the region that are read (and as many below at most): 2^size
  int margin() const { return 1 << (size < 1 ? 1 : (size > 3 ? 3 : size)); }
  // Of the h + 2 x margin() rows of a region of h rows, depthOfField() reads
  // rows[i] for the even i below readRows(h) alone (the box of n = 2^size
  // half-resolution rows reaches n / 2 of them above a row, n / 2 - 1
  // below): the others need not be rendered
  int readRows(int h) const {
    const int n = margin();
    return 2 * ((n + h - 1) / 2 + n / 2 - 1) + 1;
  }
  // Bytes of the working memory of a region of w x h pixels (never more for
  // a smaller one; size 2 needs the least, 8 bytes per pixel of width)
  size_t workBytes(int w, int h) const;
};

// Blur a region of h rows of w pixels by the depth of field, in place.
// rows[i] (h + 2 x dof.margin() of them) points at the pixels of the rows
// from margin() above the region to margin() below it, which may lie apart
// (the region in a strip, the margins rendered elsewhere), of which the
// margins' odd rows and those from dof.readRows(h) on are not read; the
// region's pixels are rows[margin() + y][x .. x + w). Where the screen ends, a
// margin's row may point at the region's row next to it. `format`: RGB565 or
// RGB565_SWAPPED (others are left as they are). depth[0] is the depth of the
// region's first pixel, `stride` elements per row, for the region's rows
// alone. `work`: dof.workBytes(w, h) bytes, 4-byte aligned. Needs no feature
// of the renderer.
void depthOfField(const DepthOfField &dof, PixelFormat format,
                  uint16_t *const *rows, int x, int w, int h,
                  const uint16_t *depth, int stride, void *work);

// ---------------------------------------------------------------------------
// Depth map (SHAPOGFX3D_DEPTH_MAP)
//
// A depth buffer drawn from another point of view while the scene is built,
// for span shaders to look up (shader.hpp, DepthMapWalker): with a matrix that
// projects along the light, a shadow map. Each texel holds the depth (NDC z
// mapped from -1..1 to 0..65535) of the nearest triangle, 0xFFFF where none.
struct DepthMap {
  uint16_t *pixels = nullptr;  // width x height, row by row
  int16_t width = 0, height = 0;
  // From the coordinates of the current matrix at beginDepthMap() (the
  // world's, when the current matrix holds the camera alone) to the clip
  // space of the map: typically projection x view of the light
  mat4f matrix = mat4f::identity();
  // Set by the renderer (beginRender()): from screen coordinates (x, y in
  // pixels, the NDC depth of the screen, 1) to the map's homogeneous
  // coordinates (x, y in texels, depth 0..65535, w). Column-major.
  float screenToMap[16] = {};
  // Optional, tileBytes() of memory or nullptr: the nearest and the farthest
  // depth of each square of TILE x TILE texels, filled in by beginRender().
  // With it DepthMapWalker passes over pixels whose neighborhood in the map
  // is all in front of them or all behind them (most of the pixels of a
  // shadow map: open ground and the inside of shadows) without looking at
  // each texel.
  static constexpr int TILE = 8;
  uint16_t *tiles = nullptr;
  int tileColumns() const { return (width + TILE - 1) / TILE; }
  int tileRows() const { return (height + TILE - 1) / TILE; }
  size_t tileBytes() const {
    return (size_t)tileColumns() * (size_t)tileRows() * 2 * sizeof(uint16_t);
  }
};

namespace DepthMapFlags {
// Draw the triangles that follow into the depth map (default on)
constexpr uint32_t WRITE = 1u << 0;
// Also those of additive materials (BlendMode::ADD; default off)
constexpr uint32_t INCLUDE_ADD = 1u << 1;
// Into the depth map only, not into the scene: stand-ins that cast shadows
constexpr uint32_t MAP_ONLY = 1u << 2;
// Leave out the triangles that face the map's viewer (front) or face away
// from it (back), by the winding of their projection into the map
constexpr uint32_t CULL_FRONT = 1u << 3;
constexpr uint32_t CULL_BACK = 1u << 4;
constexpr uint32_t DEFAULT = WRITE;
}  // namespace DepthMapFlags

// ---------------------------------------------------------------------------
// Initialization parameters
//
// Obtain the defaults from defaultConfig(), adjust what needs adjusting and
// pass the result to Graphics3D::init(). New members may be added later with
// a default that preserves the current behavior.
struct Config {
  int16_t screenWidth = 0;
  int16_t screenHeight = 0;
  void *arena = nullptr;   // working memory (8-byte aligned internally)
  size_t arenaSize = 0;    // size of the arena in bytes
  int spanCapacity = 0;    // spans held per scanline; 0 selects the default
                           // (a quarter of the arena left after the fixed
                           // part, clamped to 32..512). Spans beyond the
                           // capacity are dropped, which leaves holes in the
                           // picture; Stats::spanPeak tells how many a scene
                           // really needs, so a tuned value gives the rest of
                           // the arena to the triangle buffer. Each render
                           // context has a pool of this many.
  int renderContexts = 1;  // render() calls that may run at the same time
                           // (1..4, see render(ctx, ...)). Each costs a span
                           // pool, 4 bytes per screen row and 2 bytes per
                           // primitive.
};

inline Config defaultConfig(int16_t w, int16_t h, void *arena,
                            size_t arenaSize) {
  Config cfg;
  cfg.screenWidth = w;
  cfg.screenHeight = h;
  cfg.arena = arena;
  cfg.arenaSize = arenaSize;
  return cfg;
}

// Internal structures (defined in gfx3d.cpp)
namespace detail {
// Fixed-point copies of the current matrix (rotation / scale Q18,
// translation 16.16), the projection and the lights, kept by the
// fixed-point vertex stage (SHAPOGFX3D_FIXED_POINT) and refreshed when the
// float originals change. Present, but unused, in the float build.
struct MatQ {
  int32_t r[9];  // column-major, r[col * 3 + row]
  int32_t t[3];
};
struct ProjQ {
  uint8_t kind;              // ProjKind
  int32_t zNear;             // 16.16
  int32_t fx, fy;            // perspective: focal length, 8.8 px
  int32_t cx, cy;            // screen center, 16.16 px
  int32_t zA, zB;            // perspective: z = zA (8.24) + zB (16.16) / w
  int32_t sxScale, syScale;  // orthographic: px per unit, Q16
  int32_t sxOff, syOff;      // orthographic: 16.16 px
  int32_t zScale, zOff;      // orthographic: Q24 per unit, 8.24
  int32_t m[16];             // generic: the projection matrix, Q18
};
struct LightQ {
  int32_t dir[3];  // view space, towards the scene, Q15
  int32_t col[3];  // 8.8
  int32_t env[3];  // 8.8
};
// From the NDC depth of a record (8.24) to a distance along the view axis in
// some unit, in integers: c / ((a - z) >> shift) for a perspective
// projection, ((z - a) * c) >> 32 for an orthographic one (DepthQ::eval() in
// gfx3d.cpp). Derived from the projection by beginRender().
struct DepthQ {
  uint8_t kind;  // 0: unknown projection, 1: perspective, 2: orthographic
  int8_t shift;
  int32_t a, c;
};
// Fog as render() applies it (SHAPOGFX3D_FOG), derived by beginRender()
struct FogQ {
  DepthQ depth;       // to u = d / range, Q12
  uint16_t lut[65];   // fog factor (0..4096) at u = i / 64
  uint32_t color;     // ARGB8888
};
struct ViewPos;
struct ShadedVertex;
struct VertexQ;
struct VertexStage;
struct TriHead;
struct PlaneSet;
struct RenderContext;
struct LayerDesc;
struct Span;
struct StackEntry;
struct CachedVertex;
struct UnlitVertex;
struct PrimSetup;
}  // namespace detail

// ---------------------------------------------------------------------------
// Graphics3D
//
// All working memory is carved from the arena passed to init(); the library
// never calls malloc/new. Multiple Graphics3D instances may coexist, each with
// its own arena. All angles are in radians.

// A frame sent as a stream of strips (Graphics3D::beginStream()).
//
// A hook draws 2D under or over the 3D picture of a strip, for example with a
// Graphics2D of the calling core whose target is strip.target and whose
// translation is (-strip.x, -strip.y); `user` is what stepStream() was given.
using StripHook = void (*)(void *user, const gfx2d::Strip &strip);

struct StreamConfig {
  gfx2d::StripQueue *queue = nullptr;
  // The region of the screen; w or h of 0: up to the screen's right or
  // bottom edge
  int16_t x = 0, y = 0, w = 0, h = 0;
  // Before and after the strip is rendered. What an underlay draws shows
  // where no primitive covers it only with disableClear().
  StripHook underlay = nullptr, overlay = nullptr;
  // Depth output of each strip (SHAPOGFX3D_DEPTH_OUTPUT), for an overlay
  // that filters the strip by the depth around it: per render context a
  // buffer of (strip height + 2 x depthMargin) rows of the region's width,
  // whose row 0 is depthMargin rows above the strip's first. The margins are
  // rendered for their depth alone. nullptr: no depth output.
  uint16_t *depth[4] = {};
  int16_t depthMargin = 0;
  float depthScale = 256.0f;  // DepthOutput::scale
};

enum class StreamStatus : uint8_t {
  DREW,  // a strip was rendered and committed
  BUSY,  // no strip was free
  DONE,  // every row of the frame has been taken (by any context)
};

class Graphics3D {
 public:
  Graphics3D() = default;
  Graphics3D(const Graphics3D &) = delete;
  Graphics3D &operator=(const Graphics3D &) = delete;
  Graphics3D(Graphics3D &&) = default;
  Graphics3D &operator=(Graphics3D &&) = default;

  // Initialize from a Config (see defaultConfig()).
  void init(const Config &cfg);
  // Initialize with the default parameters (w, h: screen size; arena,
  // arenaSize: working memory).
  void init(int16_t w, int16_t h, void *arena, size_t arenaSize) {
    init(defaultConfig(w, h, arena, arenaSize));
  }
  void
  deinit();  // release the arena (the renderer becomes unusable until init())

  void beginScene();  // start building a scene
  void endScene();    // finish building a scene

  // Open a new layer (see LayerFlags). Everything added afterwards is drawn in
  // front of everything added before, so layers must be opened back to front.
  // The layer is closed by the next beginLayer(), by endLayer() or by
  // endScene(); beginScene() opens the first layer implicitly. Ignored (and
  // counted in Stats::layersDropped) when all layers are in use.
  void beginLayer(uint32_t flags = 0);
  // Close the current layer. What follows goes into a new layer with the
  // default flags, still in front of everything before it.
  void endLayer();

  void loadIdentity();             // reset the current matrix to identity
  void translate(const vec3f &v);  // apply a translation to the current matrix
  void translate(float x, float y, float z);  // same
  void rotate(float angle,
              const vec3f &axis);  // apply a rotation to the current matrix
  void rotate(float angle, float x, float y, float z);  // same
  void scale(const vec3f &v);  // apply a scaling to the current matrix
  void scale(float x, float y, float z);  // same
  void transform(const mat4f &m);         // multiply the current matrix by m
  // Multiply the current matrix by a view matrix looking from eye towards
  // target. With nothing on the stack this is taken for the camera, and
  // setEnvironmentMapAxes() is called as well.
  void lookAt(const vec3f &eye, const vec3f &target,
              const vec3f &up = {0, 1, 0});

  // Push the current matrix and material onto the stack (SHAPOGFX3D_STACK_DEPTH
  // levels, 16 by default).
  // Returns false (and pushes nothing) when the stack is full.
  bool pushState();
  void popState();  // restore the matrix and material from the stack

  void setMaterial(const Material &mat);     // set the current material
  void putPrimitive(const Primitive &prim);  // add a primitive to the scene

  // Skinning (SHAPOGFX3D_SKIN): the joint matrices that putPrimitive() moves
  // the vertices of a buffer with VertexBuffer::weights by, each from the
  // bind pose of the mesh to the space of the current matrix (gfx3d/rig.hpp
  // computes them from a pose). Read by putPrimitive() only, so the array
  // needs to stay valid until the primitives are put, not until render().
  // At most SHAPOGFX3D_SKIN_JOINTS (64) are used; a vertex's weight on a
  // joint beyond `count` is dropped. nullptr or 0: none, and skinned buffers
  // are drawn as stored. Not part of pushState(); beginScene() clears it.
  void setSkin(const mat4f *joints, int count);

  // Size of POINTS in pixels (a square, default 1, at most 64)
  void setPointSize(int pixels) {
    pointSize_ = pixels < 1 ? 1 : (pixels > 64 ? 64 : pixels);
  }
  int pointSize() const { return pointSize_; }
  // Depth bias added to the NDC depth of every primitive emitted afterwards
  // (NDC range -1..1; negative brings it nearer). Use a small negative value to
  // draw lines on top of coplanar polygons without z-fighting.
  void setDepthBias(float bias) { depthBias_ = bias; }
  float depthBias() const { return depthBias_; }
  // --- Basic shapes
  // ----------------------------------------------------------- All shapes are
  // centered at `center`, have their axis along +Y, outward normals and
  // counter-clockwise front faces. Segment counts are clamped to [3, 64]
  // (segmentsV of putSphereUV to [2, 64]) and subdivision counts to [1, 64].
  // Vertex colors are white.
  //
  // Box; divs: subdivisions per edge of each face
  void putCube(const vec3f &center, const vec3f &size, int divs = 1);
  // Rectangle in the XZ plane facing +Y (single-sided). u runs along +X, v
  // along +Z.
  void putPlane(const vec3f &center, float sizeX, float sizeZ, int divsX = 1,
                int divsZ = 1);
  // Disk in the XZ plane facing +Y (single-sided); u/v map its bounding square
  void putDisk(const vec3f &center, float radius, int segments = 16);
  // UV sphere: u = longitude (around +Y), v = 0 at the north pole (+Y), 1 at
  // the south pole
  void putSphereUV(const vec3f &center, float radius, int segmentsU = 16,
                   int segmentsV = 8);
  // Geodesic sphere from a subdivided icosahedron; level 0..4 (20 x 4^level
  // triangles). UVs are equirectangular like putSphereUV, with the seam and
  // poles fixed per face.
  void putIcosphere(const vec3f &center, float radius, int level = 2);
  // Cylinder along +Y; heightDivs: rings along the height; caps: closed ends.
  // Side u = around the axis, v = 0 at the top, 1 at the bottom.
  void putCylinder(const vec3f &center, float radius, float height,
                   int segments = 16, int heightDivs = 1, bool caps = true);
  // Truncated cone (radiusTop = 0 for a cone); same conventions as putCylinder
  void putCone(const vec3f &center, float radiusBottom, float radiusTop,
               float height, int segments = 16, int heightDivs = 1,
               bool caps = true);
  // Torus around +Y; u = around the ring, v = around the tube
  void putTorus(const vec3f &center, float majorRadius, float minorRadius,
                int majorSegments = 24, int minorSegments = 12);
  // Line segment (unlit, 1 pixel wide) and box outline (12 edges)
  void putLine(const vec3f &a, const vec3f &b);
  void putWireCube(const vec3f &center, const vec3f &size);

  // --- Static scenes
  // ------------------------------------------------------------
  void putMesh(const Mesh &mesh);
  // Push, apply node.transform (after the visitor may adjust it), draw the
  // mesh, recurse into the children, pop. Skipped (and counted) when the stack
  // is full.
  void putNode(const Node &node, NodeVisitor *visitor = nullptr);
  void putScene(const Scene &scene, NodeVisitor *visitor = nullptr);

  // Set a directional light (dir is transformed by the current matrix at call
  // time).
  void enableParallelLight(const vec3f &dir, const colorf &col);
  void disableParallelLight();

  void enableEnvironmentLight(const colorf &col);  // set the ambient light
  void disableEnvironmentLight();

  // Take the axes of the current matrix for those of the environment maps
  // (MaterialFlags::ENV_MAP). Call it where the current matrix holds just the
  // camera, as for a light given in world space; a further rotation first
  // turns the environment. Kept until the next call, over beginScene() too;
  // initially the axes of the view (+Y up on the screen).
  void setEnvironmentMapAxes();

  // Background: pixels not covered by any span are filled with the clear color.
  // With the clear disabled they keep the previous content of the target, so a
  // scene can be rendered on top of a 2D background.
  void setClearColor(
      const colorf &col);  // set the background color (and enable clearing)
  void disableClear();
  bool isClearEnabled() const { return clearEnabled_; }

  // Fog (SHAPOGFX3D_FOG; see FogMode). Linear between the distances start
  // and end along the view axis; exponential with `density` per unit. Read
  // by beginRender(), with the projection: changes apply to the next frame.
  void enableFog(const colorf &color, float start, float end);
  void enableFogExp(const colorf &color, float density, bool squared = false);
  void disableFog() { fogMode_ = FogMode::NONE; }
  FogMode fogMode() const { return fogMode_; }

  // Depth map (SHAPOGFX3D_DEPTH_MAP): from here to endDepthMap() or
  // endScene() the triangles added are drawn into `map` as well (see
  // DepthMapFlags), which is cleared now. Call it after beginScene(), where
  // the current matrix holds the camera: map.matrix is taken relative to it.
  // The map must stay valid until endRender(); beginRender() fills in
  // map.screenToMap for the span shaders.
  void beginDepthMap(DepthMap &map);
  void endDepthMap() { depthMapOpen_ = false; }
  // DepthMapFlags for the triangles that follow; may change at any time
  // (DepthMapFlags::DEFAULT at beginDepthMap())
  void setDepthMapFlags(uint32_t flags) { depthMapFlags_ = flags; }
  uint32_t depthMapFlags() const { return depthMapFlags_; }

  void setPerspectiveProjection(float fovY, float aspect, float zNear,
                                float zFar);
  void setOrthographicProjection(float left, float right, float bottom,
                                 float top, float zNear, float zFar);

  void beginRender();  // start rendering (sorts the triangles)
  void endRender();    // finish rendering

  // Render the screen region (x, y, w, h) into dst at (dstX, dstY). dst must be
  // in RGB565_SWAPPED, RGB565 or RGB444; other formats are ignored. The region
  // is clipped to the screen and to dst.
  void render(int16_t x, int16_t y, int16_t w, int16_t h, const Surface &dst,
              int16_t dstX = 0, int16_t dstY = 0);
  // The same with render context ctx (0 .. Config::renderContexts - 1).
  // Calls with different contexts may run at the same time, for example one
  // per core, each rendering its own region: between beginRender() and
  // endRender() render() only reads the scene. Calls with the same context
  // must not overlap. An invalid context draws nothing.
  void render(int ctx, int16_t x, int16_t y, int16_t w, int16_t h,
              const Surface &dst, int16_t dstX = 0, int16_t dstY = 0) {
    render(ctx, x, y, w, h, dst, dstX, dstY, nullptr);
  }
  // The same, writing the depth of the region's columns into `depth` too
  // (SHAPOGFX3D_DEPTH_OUTPUT, see DepthOutput; nullptr: none). dst may be a
  // Surface without pixels: then only the depth is rendered.
  void render(int ctx, int16_t x, int16_t y, int16_t w, int16_t h,
              const Surface &dst, int16_t dstX, int16_t dstY,
              const DepthOutput *depth);

  // The frame as a stream of strips through a StripQueue, in place of
  // render(): beginStream() once per frame after beginRender(), then
  // stepStream() until it returns DONE, or finishStream(), which does that
  // and waits where no strip is free. With several render contexts each core
  // calls stepStream() / finishStream() with its own; the queue sends the
  // strips in the order of their rows. The frame is rendered (and
  // endRender() may be called) when every context has seen DONE; the last
  // strips may still be on their way to the panel then. False when the
  // region is empty or wider than the queue, or its format cannot be
  // rendered to.
  bool beginStream(const StreamConfig &cfg);
  StreamStatus stepStream(int ctx = 0, void *user = nullptr);
  void finishStream(int ctx = 0, void *user = nullptr);

  // Get statistics (call after endRender() to get the values of that frame).
  Stats getStats() const;

  // Bytes of the triangle buffer one primitive takes -- its record and its
  // entry -- by what it holds: a depth plane (a layer without
  // LayerFlags::NO_DEPTH), interpolated colors (its vertex colors differ) and
  // texture coordinates. The values depend on the build (compiled-out
  // features, SHAPOGFX3D_DEPTH_BITS, the pointer size) and, through the
  // entry, on Config::renderContexts, so budget the arena with this rather
  // than with fixed numbers. Before init() one render context is assumed.
  size_t primitiveBytes(bool depth, bool smooth, bool textured) const;

  int16_t screenWidth() const { return screenW_; }
  int16_t screenHeight() const { return screenH_; }
  bool isInitialized() const { return recBase_ != nullptr; }

 private:
  friend class VertexShaderContext;
  friend struct detail::VertexStage;

  int16_t screenW_ = 0, screenH_ = 0;

  // Triangle buffer. Primitive records vary in size (see gfx3d.cpp), so they
  // are packed downwards from the end of the region while the entry array
  // (record offset, a scanline link per render context and the row range: 8
  // bytes each with one context) grows upwards from its start; the scene is complete as long as the two have not met.
  uint8_t *recBase_ = nullptr;   // start of the region (entry array)
  uint8_t *recTop_ = nullptr;    // lowest record stored so far
  uint8_t *recEnd_ = nullptr;    // end of the region
  uint16_t *entries_ = nullptr;  // == recBase_, sorted by beginRender()
  int16_t *yRange_ = nullptr;    // 2 x triCount_: yMin, yMax of each entry in its
                                 // sorted order, placed by beginRender() after the
                                 // links; render() scans these instead of the records
  int entryBytes_ = 8;  // per primitive: the entry, a link per context, the row range
  uint8_t recShift_ = 2;  // log2 of the record offset unit (4, 8 or 16 bytes)
  int triCount_ = 0;
  int linkedCount_ = -1;  // triCount_ when beginRender() placed the links (-1:
                          // not yet); render() draws nothing while they differ

  detail::LayerDesc *layers_ = nullptr;
  int layerCount_ = 0;
  int layersDropped_ = 0;
  uint32_t layerFlags_ = 0;  // flags of the layer opened by the next primitive
  bool layerOpen_ = false;   // a layer is receiving primitives

  // What render() changes, per context (span pools, span lists, scanline
  // lists), so that several render() calls can run at the same time
  detail::RenderContext *contexts_ = nullptr;
  int contextCount_ = 0;
  int spanCapacity_ = 0;  // spans per context

  detail::StackEntry *stack_ = nullptr;
  int stackTop_ = 0;

  detail::CachedVertex *vcache_ = nullptr;

  mat4f cur_ = mat4f::identity();
  const Material *curMat_ = nullptr;

  // Skinning (setSkin()); the fixed-point stage converts the matrices into
  // skinQ_ (in the arena) at the first skinned primitive after setSkin()
  const mat4f *skin_ = nullptr;
  int skinCount_ = 0;
  bool skinQReady_ = false;
  detail::MatQ *skinQ_ = nullptr;

  // Projection. The kind lets the vertex stage skip the zero elements of the
  // matrices built by the two setters.
  enum class ProjKind : uint8_t { GENERIC, PERSPECTIVE, ORTHOGRAPHIC };
  mat4f proj_ = mat4f::identity();
  ProjKind projKind_ = ProjKind::GENERIC;
  float zNear_ = 0.1f;

  bool lightEnabled_ = false;
  vec3f lightDir_ = {0, 0, -1};  // view space, normalized
  colorf lightCol_ = {1, 1, 1, 1};

  // The world's axes in view space, unit length (setEnvironmentMapAxes())
  vec3f envAxes_[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

  bool envEnabled_ = false;
  colorf envCol_ = {0, 0, 0, 1};

  bool clearEnabled_ = true;
  colorf clearColor_ = {0, 0, 0, 1};
  gfx2d::Color clearColor8_ = 0xFF000000u;  // clearColor_ as render() uses it

  StreamConfig stream_ = {};  // of beginStream(); queue null: none

  size_t arenaSize_ = 0;
  size_t arenaFixed_ = 0;  // bytes always in use (line buckets, layer table,
                           // matrix stack, vertex cache)
  int triDropped_ = 0;
  int badIndices_ = 0;
  int nodesDropped_ = 0;

  // The span shaders of the current scene (SHAPOGFX3D_SHADER): a record
  // holds the index into this table plus 1
  const Shader *shaders_[7] = {};
  uint8_t shaderCount_ = 0;
  int shadersDropped_ = 0;
  uint8_t shaderHandle(const Shader *shader);

  int pointSize_ = 1;
  float depthBias_ = 0.0f;

  // Fog: as set, and as render() uses it (derived by beginRender())
  FogMode fogMode_ = FogMode::NONE;
  colorf fogColor_ = {0, 0, 0, 1};
  float fogStart_ = 0.0f, fogEnd_ = 1.0f, fogDensity_ = 1.0f;
  detail::FogQ fogQ_ = {};
  bool fogOn_ = false;  // fogQ_ applies to the frame being rendered

  // Depth map: the map, its matrix from view space and the flags
  DepthMap *depthMap_ = nullptr;
  bool depthMapOpen_ = false;
  uint32_t depthMapFlags_ = DepthMapFlags::DEFAULT;
  mat4f depthMapView_ = mat4f::identity();
  int depthMapTris_ = 0;
  // The texels drawn into the depth map: columns [0], [2), rows [1], [3)
  int16_t depthMapBox_[4] = {0, 0, 0, 0};
  // The map position of a vertex at view-space (x, y, z): false when it lies
  // behind the map's viewer
  bool depthMapVertex(float x, float y, float z, float out[3]) const;
  bool mapVertex(const detail::ViewPos &view, detail::CachedVertex &out) const;
  void putDepthMapTriangle(const detail::CachedVertex &a,
                           const detail::CachedVertex &b,
                           const detail::CachedVertex &c,
                           const detail::PrimSetup &ps);
  // Derive fogQ_ and the depth map's screenToMap (beginRender())
  void deriveDepthConstants();
  // Fixed-point stage (SHAPOGFX3D_FIXED_POINT): see detail::MatQ
  detail::MatQ curQ_ = {};
  detail::ProjQ projQ_ = {};
  detail::LightQ lightQ_ = {};
  int32_t envAxesQ_[3][3] = {  // envAxes_, Q15
      {1 << 15, 0, 0}, {0, 1 << 15, 0}, {0, 0, 1 << 15}};
  bool curQDirty_ = true;
  bool projQDirty_ = true;
  // The parallel light in the model space of the current matrix, kept from
  // one primitive to the next while neither changes (fixed-point stage)
  bool lightModelDirty_ = true;
  bool lightModelOk_ = false;
  vec3f lightModel_ = {};
  int32_t lightModelQ_[3] = {};
  void refreshFixed();  // bring curQ_ / projQ_ up to date with cur_ / proj_
  // A view-space point to the screen, its depth and 1 / w, in the numbers
  // of the build; false when w <= 0
  // (the position by value: three registers on Arm)
  bool project(detail::ViewPos view, detail::ShadedVertex &sv) const;
  // putPrimitive() in two steps: the constants of the vertex stage for a
  // material and buffer, then the primitive with them (putCube() reuses the
  // constants for all its quads)
  void setupPrimitive(const Material *mat, const VertexBuffer &vb,
                      detail::PrimSetup &ps);
  void putPrimitiveWith(const Primitive &prim, const Material *mat,
                        const detail::PrimSetup &ps);
  // Transformed vertex `vi` of `vb`, from the vertex cache; decodes a packed
  // vertex on a miss. Out of line: putPrimitive() calls it from every branch.
  const detail::CachedVertex &fetchVertex(const VertexBuffer &vb, uint16_t vi,
                                          const detail::PrimSetup &ps);
  bool fetchUnlitVertex(const VertexBuffer &vb, uint16_t vi,
                        const detail::PrimSetup &ps, detail::UnlitVertex &out);
  void shadeVertex(const Vertex &in, const detail::PrimSetup &ps,
                   detail::CachedVertex &out) const;
  // The lit color (0..1) of a vertex with the diffuse factor d
  inline vec3f litColor(const Vertex &in, float d, const Material &mat) const;
  // shadeVertex() by way of the material's vertex shader
  void shadeVertexCustom(const Vertex &in, uint16_t index, const VertexBuffer &vb,
                         const detail::PrimSetup &ps,
                         detail::CachedVertex &out) const;
  void shadeVertexCustom(const detail::VertexQ &in, uint16_t index,
                         const VertexBuffer &vb, const detail::PrimSetup &ps,
                         detail::CachedVertex &out) const;
  // The fixed-point stage's forms of shadeVertex() and unlitVertex(): each
  // build defines the one that takes its vertices (detail::StageVertex)
  void shadeVertex(const detail::VertexQ &in, const detail::PrimSetup &ps,
                   detail::CachedVertex &out) const;
  void unlitVertex(const detail::VertexQ &in, const detail::PrimSetup &ps,
                   detail::UnlitVertex &out) const;
  void emitTriangle(const detail::CachedVertex &a,
                    const detail::CachedVertex &b,
                    const detail::CachedVertex &c,
                    const detail::PrimSetup &prim);
  // A triangle of putPrimitive(): emitTriangle(), by way of emitEnvTriangle()
  // when it is environment-mapped
  void putTriangle(const detail::CachedVertex &a, const detail::CachedVertex &b,
                   const detail::CachedVertex &c, const detail::PrimSetup &ps);
  // emitTriangle() for an environment-mapped triangle, with the coordinates
  // adjusted where its reflections pass the seam or a pole of the map
  void emitEnvTriangle(const detail::CachedVertex &a,
                       const detail::CachedVertex &b,
                       const detail::CachedVertex &c,
                       const detail::PrimSetup &ps);
  // Reserve `size` bytes for a primitive record and register its entry;
  // nullptr when the triangle buffer is full. openLayer() is called first, so
  // the record belongs to the current layer.
  uint8_t *allocRecord(size_t size);
  // Store a primitive whose header and planes are complete (see PlaneSet)
  void storePrimitive(const detail::TriHead &h, const detail::PlaneSet &ps,
                      bool smooth, bool textured);
  // Float setup of a culled-in triangle; CLIP: it reaches beyond the guard
  // band and is clipped to it
  template <bool CLIP>
  void emitTriangleSetup(const detail::CachedVertex &a,
                         const detail::CachedVertex &b,
                         const detail::CachedVertex &c,
                         const detail::PrimSetup &prim);
  uint8_t layerByte();  // id of the current layer, opening one if needed
  void unlitVertex(const Vertex &in, const detail::PrimSetup &ps,
                   detail::UnlitVertex &out) const;
  void emitLine(detail::UnlitVertex a, detail::UnlitVertex b,
                const Material *mat);
  void emitPoint(const detail::UnlitVertex &a, const Material *mat);
};

}  // namespace shapoco::gfx3d

#endif
