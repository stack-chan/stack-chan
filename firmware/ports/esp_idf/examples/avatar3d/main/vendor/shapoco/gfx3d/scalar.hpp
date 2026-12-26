#ifndef SHAPOGFX3D_SCALAR_HPP
#define SHAPOGFX3D_SCALAR_HPP

// scalar: the number a vertex shader computes with. A float, or with
// SHAPOGFX3D_FIXED_POINT=1 a 16.16 fixed-point number (gfx2d::fixed16q16:
// +-32768 in steps of 1/65536), so that a shader costs no float library calls
// on a core without an FPU. vec2s and vec3s are its vectors. In a float build
// all three are float, vec2f and vec3f under other names.
//
// A shader written with these types, with constants as 0.3_s or scalar(0.3f)
// and with the functions below is the same source for both builds:
//
//   using namespace shapoco::gfx3d::literals;
//   const scalar lit = 0.4_s + 0.6_s * clamp01(dot(in.normal, light));
//
// SHAPOGFX3D_FIXED_POINT must be the same for the application and for the
// library (CMake and ESP-IDF pass it on; elsewhere define it for the whole
// build). A program that uses shaders does not link otherwise.
//
// In fixed point, mind the range: a product beyond +-32768 overflows, so the
// squared length of a vector longer than 181 does. length(), normalize() and
// the division are safe for any vector; dot(v, v) is not.

#include <cmath>

#include "shapoco/gfx2d/fixed.hpp"
#include "shapoco/gfx3d/math3d.hpp"

#ifndef SHAPOGFX3D_FIXED_POINT
#define SHAPOGFX3D_FIXED_POINT 0
#endif

namespace shapoco::gfx3d {

// The functions of scalar for a float, in either build (so that a template
// over the number's type, or the application's float code, can use them)
static inline float absolute(float v) { return std::fabs(v); }
static inline float clamp(float v, float lo, float hi) { return clampf(v, lo, hi); }
static inline float squareRoot(float v) { return std::sqrt(v); }
static inline float inverseSqrt(float v) { return 1.0f / std::sqrt(v); }
// (without floor(), a library call on most microcontrollers)
static inline int floorInt(float v) {
  const int i = (int)v;
  return i - (v < (float)i ? 1 : 0);
}
static inline int roundInt(float v) { return (int)(v + (v < 0 ? -0.5f : 0.5f)); }
static inline float toFloat(float v) { return v; }

#if SHAPOGFX3D_FIXED_POINT

using scalar = gfx2d::fixed16q16;
using gfx2d::absolute;
using gfx2d::clamp;
using gfx2d::clamp01;
using gfx2d::floorInt;
using gfx2d::inverseSqrt;
using gfx2d::lerp;
using gfx2d::roundInt;
using gfx2d::squareRoot;

struct vec2s {
  scalar x, y;
};
struct vec3s {
  scalar x, y, z;
};

constexpr vec2s operator+(const vec2s &a, const vec2s &b) { return {a.x + b.x, a.y + b.y}; }
constexpr vec2s operator-(const vec2s &a, const vec2s &b) { return {a.x - b.x, a.y - b.y}; }
constexpr vec2s operator-(const vec2s &a) { return {-a.x, -a.y}; }
constexpr vec2s operator*(const vec2s &a, scalar s) { return {a.x * s, a.y * s}; }
constexpr vec3s operator+(const vec3s &a, const vec3s &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr vec3s operator-(const vec3s &a, const vec3s &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr vec3s operator-(const vec3s &a) { return {-a.x, -a.y, -a.z}; }
constexpr vec3s operator*(const vec3s &a, scalar s) { return {a.x * s, a.y * s, a.z * s}; }

// (the products summed in 64 bits and shifted once)
constexpr scalar dot(const vec2s &a, const vec2s &b) {
  return scalar::fromRaw(gfx2d::detail::fit<int32_t>((gfx2d::mulWide(a.x, b.x).raw + gfx2d::mulWide(a.y, b.y).raw) >> 16));
}
constexpr scalar dot(const vec3s &a, const vec3s &b) {
  return scalar::fromRaw(gfx2d::detail::fit<int32_t>(
      (gfx2d::mulWide(a.x, b.x).raw + gfx2d::mulWide(a.y, b.y).raw + gfx2d::mulWide(a.z, b.z).raw) >> 16));
}
constexpr vec3s cross(const vec3s &a, const vec3s &b) {
  constexpr auto part = [](scalar p, scalar q, scalar r, scalar s) {
    return scalar::fromRaw(gfx2d::detail::fit<int32_t>((gfx2d::mulWide(p, q).raw - gfx2d::mulWide(r, s).raw) >> 16));
  };
  return {part(a.y, b.z, a.z, b.y), part(a.z, b.x, a.x, b.z), part(a.x, b.y, a.y, b.x)};
}
constexpr vec2s lerp(const vec2s &a, const vec2s &b, scalar t) { return {lerp(a.x, b.x, t), lerp(a.y, b.y, t)}; }
constexpr vec3s lerp(const vec3s &a, const vec3s &b, scalar t) {
  return {lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t)};
}

// The length of any vector (the squares are summed in 64 bits), to 16
// significant bits and limited to the range
constexpr scalar length(const vec3s &a) {
  const uint64_t sum = (uint64_t)((int64_t)a.x.raw * a.x.raw) + (uint64_t)((int64_t)a.y.raw * a.y.raw) +
                       (uint64_t)((int64_t)a.z.raw * a.z.raw);
  const uint32_t len = gfx2d::detail::isqrt64(sum);
  return scalar::fromRaw(len > (uint32_t)INT32_MAX ? INT32_MAX : (int32_t)len);
}
// The unit vector along any vector, to about 14 bits: an integer square root,
// one 32-bit division and three 16 x 16-bit products. {0, 0, 0} for a zero.
constexpr vec3s normalize(const vec3s &a) {
  const uint32_t ax = (uint32_t)(a.x.raw < 0 ? -a.x.raw : a.x.raw), ay = (uint32_t)(a.y.raw < 0 ? -a.y.raw : a.y.raw),
                 az = (uint32_t)(a.z.raw < 0 ? -a.z.raw : a.z.raw);
  uint32_t m = ax | ay | az;
  if (m == 0) return {0, 0, 0};
  // The largest component to 30 bits: the length then has 30 or 31
  int up = 0;
  while (m < (1u << 29)) m <<= 1, up++;
  const int down = m >= (1u << 30) ? 1 : 0;
  auto scaled = [=](int32_t v) -> int32_t { return down ? v >> 1 : (int32_t)((uint32_t)v << up); };
  const int32_t x = scaled(a.x.raw), y = scaled(a.y.raw), z = scaled(a.z.raw);
  const uint32_t len = gfx2d::detail::isqrt64((uint64_t)((int64_t)x * x) + (uint64_t)((int64_t)y * y) +
                                              (uint64_t)((int64_t)z * z));
  const int32_t rcp = (int32_t)((1u << 30) / (len >> 15));  // 2^30 / (len / 2^15), up to 2^16
  auto part = [=](int32_t v) { return scalar::fromRaw(((v >> 15) * rcp) >> 14); };
  return {part(x), part(y), part(z)};
}

// A channel of a color, 0..255, as 0..1
constexpr scalar byteToUnit(int c) { return scalar::fromRaw((c << 8) + c + (c >> 7)); }
// The same times k (below 128): a color's channel under a light
constexpr scalar byteToUnit(int c, scalar k) {
  const int32_t p = k.raw * c;
  return scalar::fromRaw((p + (p >> 8)) >> 8);
}
// (a conversion at run time: a float library call on a core without an FPU)
constexpr scalar toScalar(float v) { return scalar(v); }
constexpr float toFloat(scalar v) { return v.toFloat(); }
constexpr vec2s toVec2s(const vec2f &v) { return {scalar(v.x), scalar(v.y)}; }
constexpr vec3s toVec3s(const vec3f &v) { return {scalar(v.x), scalar(v.y), scalar(v.z)}; }
constexpr vec2f toVec2f(const vec2s &v) { return {v.x.toFloat(), v.y.toFloat()}; }
constexpr vec3f toVec3f(const vec3s &v) { return {v.x.toFloat(), v.y.toFloat(), v.z.toFloat()}; }

#else  // SHAPOGFX3D_FIXED_POINT

using scalar = float;
using vec2s = vec2f;
using vec3s = vec3f;

constexpr float byteToUnit(int c) { return (float)c * (1.0f / 255); }
constexpr float byteToUnit(int c, float k) { return (float)c * (k * (1.0f / 255)); }
constexpr float toScalar(float v) { return v; }
constexpr vec2f toVec2s(const vec2f &v) { return v; }
constexpr vec3f toVec3s(const vec3f &v) { return v; }
constexpr vec2f toVec2f(const vec2f &v) { return v; }
constexpr vec3f toVec3f(const vec3f &v) { return v; }

#endif  // SHAPOGFX3D_FIXED_POINT

// Constants: 0.3_s, 2_s
inline namespace literals {
constexpr scalar operator""_s(long double v) { return scalar((float)v); }
constexpr scalar operator""_s(unsigned long long v) { return scalar((int)v); }
}  // namespace literals

}  // namespace shapoco::gfx3d

#endif
