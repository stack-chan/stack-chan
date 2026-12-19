#ifndef SHAPOGFX2D_NOISE_HPP
#define SHAPOGFX2D_NOISE_HPP

// Hashes, value noise and a small random number generator for procedural
// textures, terrain and particles. Header-only, deterministic (the same
// result on every target and run, unlike rand()) and without any state or
// table of its own. Not included by graphics2d.hpp or gfx3d.hpp.

#include <cmath>
#include <cstdint>

#include "shapoco/gfx2d/math2d.hpp"

namespace shapoco::gfx2d {

// Well mixed 32 bits of one integer, or of a grid cell and a seed
static inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}
static inline uint32_t hash32(int x, int y, uint32_t seed) {
  return hash32((uint32_t)x * 374761393u + (uint32_t)y * 668265263u +
                seed * 2246822519u);
}

// The same as a float, 0 <= v < 1
static inline float hash01(uint32_t x) {
  return (float)(hash32(x) & 0xffffffu) / 16777216.0f;
}
static inline float hash01(int x, int y, uint32_t seed) {
  return (float)(hash32(x, y, seed) & 0xffffffu) / 16777216.0f;
}

// Value noise: random values (0..1) at the integer points, smoothly
// interpolated between them
static inline float valueNoise(float x, float y, uint32_t seed = 0) {
  // (floor() is a library call on most microcontrollers)
  int xi = (int)x, yi = (int)y;
  if (x < (float)xi) xi--;
  if (y < (float)yi) yi--;
  float fx = x - (float)xi, fy = y - (float)yi;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  const float n00 = hash01(xi, yi, seed), n10 = hash01(xi + 1, yi, seed);
  const float n01 = hash01(xi, yi + 1, seed),
              n11 = hash01(xi + 1, yi + 1, seed);
  const float n0 = n00 + (n10 - n00) * fx;
  const float n1 = n01 + (n11 - n01) * fx;
  return n0 + (n1 - n0) * fy;
}

// Fractal sum of `octaves` (at least 1) value noises, each at about twice the
// frequency and half the amplitude of the one before: -1..1, mostly near 0
static inline float fbm(float x, float y, int octaves, uint32_t seed = 0) {
  float sum = 0, amp = 0.5f, norm = 0;
  for (int i = 0; i < octaves; i++) {
    sum += (valueNoise(x, y, seed + (uint32_t)i * 7919u) * 2 - 1) * amp;
    norm += amp;
    x = x * 2.03f + 17.1f;
    y = y * 1.97f + 31.7f;
    amp *= 0.5f;
  }
  return sum / norm;
}

// A small random number generator (xorshift32): a stream of its own per
// object, repeatable from its seed. Not for cryptography.
class Rng {
 public:
  explicit Rng(uint32_t seed = 1) : s_(seed ? seed : 1) {}
  uint32_t next() {
    s_ ^= s_ << 13;
    s_ ^= s_ >> 17;
    s_ ^= s_ << 5;
    return s_;
  }
  // 0 <= v < 1
  float uniform() { return (float)(next() & 0xffffffu) / 16777216.0f; }
  float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }
  // 0..n-1 (n >= 1)
  int below(int n) { return (int)(next() % (uint32_t)n); }

 private:
  uint32_t s_;
};

}  // namespace shapoco::gfx2d

#endif
