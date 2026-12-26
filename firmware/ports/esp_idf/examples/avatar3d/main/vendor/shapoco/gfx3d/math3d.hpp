#ifndef SHAPOGFX3D_MATH3D_HPP
#define SHAPOGFX3D_MATH3D_HPP

#include <cmath>
#include <cstdint>

#include "shapoco/gfx2d/math2d.hpp"

namespace shapoco::gfx3d {

// 2D types are shared with shapoco::gfx2d and re-exported here for convenience.
using gfx2d::clamp01;
using gfx2d::clampf;
using gfx2d::colorf;
using gfx2d::lerp;
using gfx2d::smoothstep;
using gfx2d::vec2f;

// ---------------------------------------------------------------------------
// vec3f

struct vec3f {
  float x, y, z;
};

static inline vec3f operator+(const vec3f &a, const vec3f &b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}
static inline vec3f operator-(const vec3f &a, const vec3f &b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
static inline vec3f operator-(const vec3f &a) { return {-a.x, -a.y, -a.z}; }
static inline vec3f operator*(const vec3f &a, float s) {
  return {a.x * s, a.y * s, a.z * s};
}

static inline float dot(const vec3f &a, const vec3f &b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline vec3f cross(const vec3f &a, const vec3f &b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static inline float length(const vec3f &a) { return std::sqrt(dot(a, a)); }

static inline vec3f normalize(const vec3f &a) {
  float len = length(a);
  if (len <= 0.0f) return {0, 0, 0};
  return a * (1.0f / len);
}

static inline vec3f lerp(const vec3f &a, const vec3f &b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

// The direction of travel `in` after a mirror of unit normal n
static inline vec3f reflect(const vec3f &in, const vec3f &n) {
  return in - n * (2.0f * dot(n, in));
}

// ---------------------------------------------------------------------------
// mat4f (column-major, OpenGL compatible)

struct mat4f {
  float m[16];  // m[col * 4 + row]

  static mat4f identity() {
    mat4f r = {};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
  }

  static mat4f translation(float x, float y, float z) {
    mat4f r = identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
  }

  // angle: radians. axis need not be normalized (normalized internally).
  static mat4f rotation(float angle, const vec3f &axis) {
    vec3f n = normalize(axis);
    float c = std::cos(angle), s = std::sin(angle), ic = 1.0f - c;
    mat4f r = identity();
    r.m[0] = c + n.x * n.x * ic;
    r.m[1] = n.y * n.x * ic + n.z * s;
    r.m[2] = n.z * n.x * ic - n.y * s;
    r.m[4] = n.x * n.y * ic - n.z * s;
    r.m[5] = c + n.y * n.y * ic;
    r.m[6] = n.z * n.y * ic + n.x * s;
    r.m[8] = n.x * n.z * ic + n.y * s;
    r.m[9] = n.y * n.z * ic - n.x * s;
    r.m[10] = c + n.z * n.z * ic;
    return r;
  }

  static mat4f scaling(float x, float y, float z) {
    mat4f r = identity();
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
  }

  // fovY: radians
  static mat4f perspective(float fovY, float aspect, float zNear, float zFar) {
    float f = 1.0f / std::tan(fovY * 0.5f);
    mat4f r = {};
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (zFar + zNear) / (zNear - zFar);
    r.m[11] = -1.0f;
    r.m[14] = 2.0f * zFar * zNear / (zNear - zFar);
    return r;
  }

  static mat4f orthographic(float left, float right, float bottom, float top,
                            float zNear, float zFar) {
    mat4f r = identity();
    r.m[0] = 2.0f / (right - left);
    r.m[5] = 2.0f / (top - bottom);
    r.m[10] = -2.0f / (zFar - zNear);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = -(zFar + zNear) / (zFar - zNear);
    return r;
  }

  // View matrix looking from eye towards target (like gluLookAt)
  static mat4f lookAt(const vec3f &eye, const vec3f &target, const vec3f &up) {
    vec3f f = normalize(target - eye);
    vec3f s = normalize(cross(f, up));
    vec3f u = cross(s, f);
    mat4f r = identity();
    r.m[0] = s.x, r.m[4] = s.y, r.m[8] = s.z;
    r.m[1] = u.x, r.m[5] = u.y, r.m[9] = u.z;
    r.m[2] = -f.x, r.m[6] = -f.y, r.m[10] = -f.z;
    r.m[12] = -dot(s, eye);
    r.m[13] = -dot(u, eye);
    r.m[14] = dot(f, eye);
    return r;
  }

  // Rotation from a unit quaternion (x, y, z, w)
  static mat4f fromQuaternion(float x, float y, float z, float w) {
    mat4f r = identity();
    r.m[0] = 1 - 2 * (y * y + z * z);
    r.m[1] = 2 * (x * y + z * w);
    r.m[2] = 2 * (x * z - y * w);
    r.m[4] = 2 * (x * y - z * w);
    r.m[5] = 1 - 2 * (x * x + z * z);
    r.m[6] = 2 * (y * z + x * w);
    r.m[8] = 2 * (x * z + y * w);
    r.m[9] = 2 * (y * z - x * w);
    r.m[10] = 1 - 2 * (x * x + y * y);
    return r;
  }

  mat4f operator*(const mat4f &o) const {
    mat4f r;
    for (int col = 0; col < 4; col++) {
      for (int row = 0; row < 4; row++) {
        float sum = 0.0f;
        for (int k = 0; k < 4; k++) {
          sum += m[k * 4 + row] * o.m[col * 4 + k];
        }
        r.m[col * 4 + row] = sum;
      }
    }
    return r;
  }

  // The inverse matrix (general 4x4, by cofactors); the identity when the
  // matrix is singular.
  mat4f inverse() const {
    const float *a = m;
    mat4f r;
    float *o = r.m;
    o[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
           a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    o[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
           a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    o[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
           a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    o[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
            a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    o[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
           a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    o[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
           a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    o[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
           a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    o[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
            a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    o[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
           a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    o[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
           a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    o[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
            a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    o[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
            a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    o[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
           a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    o[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
           a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    o[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
            a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    o[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
            a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    const float det = a[0] * o[0] + a[1] * o[4] + a[2] * o[8] + a[3] * o[12];
    if (det == 0.0f || det != det) return identity();
    const float k = 1.0f / det;
    for (int i = 0; i < 16; i++) o[i] *= k;
    return r;
  }

  // Transform a point (w = 1 assumed, no perspective divide).
  vec3f transformPoint(const vec3f &v) const {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12],
        m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13],
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14],
    };
  }

  // Transform a point and also return the resulting w.
  vec3f transformPoint4(const vec3f &v, float &wOut) const {
    wOut = m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15];
    return transformPoint(v);
  }

  // Transform a direction vector (translation ignored).
  vec3f transformDir(const vec3f &v) const {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z,
        m[1] * v.x + m[5] * v.y + m[9] * v.z,
        m[2] * v.x + m[6] * v.y + m[10] * v.z,
    };
  }
};

// Screen position (pixels, origin at the top left, y down) of the point p for
// viewProj = projection x view and a screen of w x h pixels: for placing 2D
// things (labels, flares) on a 3D scene. False when p is behind the camera;
// the position may lie outside the screen.
static inline bool projectToScreen(const mat4f &viewProj, const vec3f &p, int w,
                                   int h, vec2f &out) {
  float cw;
  const vec3f c = viewProj.transformPoint4(p, cw);
  if (cw <= 1e-4f) return false;
  out = {(c.x / cw * 0.5f + 0.5f) * (float)w,
         (0.5f - c.y / cw * 0.5f) * (float)h};
  return true;
}

// The inverse of projectToScreen(): the ray through the screen position (x,
// y) for viewProj and a screen of w x h pixels, its origin on the near plane
// and its unit direction, in the space viewProj maps from (the world, for
// projection x view). For finding what a tap points at. False when viewProj
// cannot be inverted.
static inline bool screenToRay(const mat4f &viewProj, float x, float y, int w,
                               int h, vec3f &origin, vec3f &dir) {
  if (w <= 0 || h <= 0) return false;
  const mat4f inv = viewProj.inverse();
  const float nx = x / (float)w * 2.0f - 1.0f, ny = 1.0f - y / (float)h * 2.0f;
  float wn, wf;
  const vec3f n = inv.transformPoint4({nx, ny, -1.0f}, wn);
  const vec3f f = inv.transformPoint4({nx, ny, 1.0f}, wf);
  if (!(std::fabs(wn) > 1e-20f) || !(std::fabs(wf) > 1e-20f)) return false;
  origin = n * (1.0f / wn);
  dir = normalize(f * (1.0f / wf) - origin);
  return dir.x != 0.0f || dir.y != 0.0f || dir.z != 0.0f;
}

// ---------------------------------------------------------------------------
// Environment maps (MaterialFlags::ENV_MAP)
//
// The map holds every direction of the world (+Y up) in the equirectangular
// projection (longitude and latitude): straight up is the whole top edge, the
// horizon the middle row, straight down the whole bottom edge. +X is at the
// center (u = 0.5), +Z at u = 0.75, -X at the left and right edges, which
// meet, and -Z at u = 0.25: what three.js and Blender use for such pictures. A
// texture twice as wide as high has square texels at the horizon; any
// width and height that are powers of two will do.
//
// SHAPOGFX3D_ENV_MAP_DISC=1 selects the projection of the versions up to 1.31
// instead. DEPRECATED: it is there for the maps made for them and will be
// removed. It must have the same value for the library and the application.
#ifndef SHAPOGFX3D_ENV_MAP_DISC
#define SHAPOGFX3D_ENV_MAP_DISC 0
#endif

#if !SHAPOGFX3D_ENV_MAP_DISC
// Texture coordinates (0..1) of the unit direction d
static inline vec2f envMapUV(const vec3f &d) {
  return {0.5f + std::atan2(d.z, d.x) * 0.159154943f,
          std::acos(clampf(d.y, -1.0f, 1.0f)) * 0.318309886f};
}

// Unit direction of the texture coordinates (u, v): the inverse of
// envMapUV(). A map of W x H texels is filled by looking at the environment
// in the direction of each texel's center, ((i + 0.5) / W, (j + 0.5) / H).
static inline vec3f envMapDir(float u, float v) {
  const float azimuth = (u - 0.5f) * 6.28318531f, polar = v * 3.14159265f;
  const float s = std::sin(polar);
  return {s * std::cos(azimuth), std::cos(polar), s * std::sin(azimuth)};
}

#else  // SHAPOGFX3D_ENV_MAP_DISC (deprecated)
// The map holds every direction of the world (+Y up) in the disc inscribed in
// the texture: straight down at the center, the horizon on the circle of
// radius 0.354 (= sqrt(2) / 4), straight up on the rim, +X to the right and
// +Z downwards. It has no seam, and every texel of the disc covers the same
// solid angle (16 / N^2 steradians for N x N texels; about 4 / N radians
// across). The corners outside the disc should hold the color of the zenith.

// Texture coordinates (0..1) of the unit direction d
static inline vec2f envMapUV(const vec3f &d) {
  const float ry = 1.0f - d.y;
  const float m = 2.0f * std::sqrt(d.x * d.x + d.z * d.z + ry * ry);
  if (m < 1e-5f) return {0.5f, 1.0f};  // straight up: anywhere on the rim
  return {0.5f + d.x / m, 0.5f + d.z / m};
}

// Unit direction of the texture coordinates (u, v): the inverse of
// envMapUV(), and straight up outside the disc. A map is filled by looking at
// the environment in the direction of each texel's center, (i + 0.5) / N.
static inline vec3f envMapDir(float u, float v) {
  const float x = 2.0f * u - 1.0f, z = 2.0f * v - 1.0f;
  const float r2 = x * x + z * z;
  if (r2 >= 1.0f) return {0, 1, 0};
  const float k = 2.0f * std::sqrt(1.0f - r2);
  return {x * k, 2.0f * r2 - 1.0f, z * k};
}
#endif

}  // namespace shapoco::gfx3d

#endif
