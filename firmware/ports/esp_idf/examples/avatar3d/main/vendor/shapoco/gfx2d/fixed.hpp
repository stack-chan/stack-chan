#ifndef SHAPOGFX2D_FIXED_HPP
#define SHAPOGFX2D_FIXED_HPP

// fixed<T, S>: a number held as an integer T with S fraction bits.
//
// - Same-format arithmetic reads like float: a + b, a - b, a * b, -a, a < b.
//   The product of two 32-bit values is taken in 64 bits and shifted back.
// - Whole numbers convert by themselves (x * 2, x + 1). A float converts
//   only when written out, fixed16q16(0.3f): a constant costs nothing, and a
//   run-time conversion (a soft-float call on a core without an FPU) shows.
//   x * 0.5f or fixed16q16 y = 0.5f does not compile (it would not be cut
//   down to a whole number without a word either).
// - Products of different formats keep every bit: mulWide(a, b) is a
//   fixed<int64_t, Sa + Sb>, to be summed and then narrowed once with
//   .to<F>() -- the idiom of a matrix row or a dot product.
// - a / b divides (two 32-bit divisions for 16 fraction bits or fewer, where
//   the quotient is good to about 15 bits; a 64-bit division otherwise) and
//   is limited to the range; a / n by a whole number divides the raw value.
// - Nothing else saturates: a sum or a product beyond the range overflows as
//   that of the integer does. Define SHAPOGFX_FIXED_CHECK=1 (a host build) to
//   count such results in fixedOverflowCount.
// - squareRoot(), inverseSqrt(), absolute(), clamp01(), clamp(), lerp(),
//   floorInt(), roundInt(): what a float has under other names (those of the
//   C library would take a float argument without a word, as an int).

#include <cstdint>
#include <type_traits>

#ifndef SHAPOGFX_FIXED_CHECK
#define SHAPOGFX_FIXED_CHECK 0
#endif

namespace shapoco::gfx2d {

#if SHAPOGFX_FIXED_CHECK
// Results that did not fit their format, since the program started
inline long fixedOverflowCount = 0;
#endif

namespace detail {
// (v as it is; counted when it is not the same number in T)
template <typename T>
constexpr T fit(int64_t v) {
#if SHAPOGFX_FIXED_CHECK
  if ((int64_t)(T)v != v) fixedOverflowCount++;
#endif
  return (T)v;
}

// floor(sqrt(v)), bit by bit: no division and no library call, 16 steps
constexpr uint32_t isqrt32(uint32_t v) {
  uint32_t r = 0, b = 1u << 30;
  while (b > v) b >>= 2;
  while (b != 0) {
    if (v >= r + b) {
      v -= r + b;
      r = (r >> 1) + b;
    } else {
      r >>= 1;
    }
    b >>= 2;
  }
  return r;
}
// The same of 64 bits, to 16 significant bits
constexpr uint32_t isqrt64(uint64_t v) {
  int sh = 0;
  while ((v >> sh) >= ((uint64_t)1 << 32)) sh += 2;
  return isqrt32((uint32_t)(v >> sh)) << (sh / 2);
}

// (a << s) / b for s <= 16 with 32-bit divisions, limited to +-INT32_MAX; 0 for
// b == 0. Exact while |b| < 2^(32 - s); beyond, good to about 31 - s bits.
constexpr int32_t divShift(int32_t a, int32_t b, int s) {
  if (b == 0) return 0;
  const bool neg = (a < 0) != (b < 0);
  uint32_t n = a < 0 ? 0u - (uint32_t)a : (uint32_t)a;
  uint32_t d = b < 0 ? 0u - (uint32_t)b : (uint32_t)b;
  const uint32_t whole = n / d;
  uint32_t r = n - whole * d;
  if (whole >= (0x80000000u >> s)) {
#if SHAPOGFX_FIXED_CHECK
    fixedOverflowCount++;
#endif
    return neg ? -INT32_MAX : INT32_MAX;
  }
  // The fraction: r < d. Where r << s would not fit, both lose low bits.
  while (d >= ((uint32_t)1 << (32 - s))) {
    d >>= 1;
    r >>= 1;
  }
  uint32_t frac = (r << s) / d;
  if (frac >= ((uint32_t)1 << s)) frac = ((uint32_t)1 << s) - 1;
  const uint32_t q = (whole << s) + frac;
  return neg ? -(int32_t)q : (int32_t)q;
}

// a * b in 64 bits. A core whose multiplier gives only the low 32 bits
// (Cortex-M0+) builds it from 16-bit halves inline; elsewhere one instruction.
constexpr int64_t mulWide32(int32_t a, int32_t b) {
#if defined(__ARM_ARCH_6M__)
  const int32_t ah = a >> 16, bh = b >> 16;
  const uint32_t al = (uint32_t)a & 0xFFFFu, bl = (uint32_t)b & 0xFFFFu;
  const int32_t hh = ah * bh;
  const int32_t m1 = ah * (int32_t)bl, m2 = (int32_t)al * bh;
  return (int64_t)(((uint64_t)(uint32_t)hh << 32) + ((uint64_t)((int64_t)m1 + m2) << 16) + (uint64_t)(al * bl));
#else
  return (int64_t)a * b;
#endif
}
}  // namespace detail

template <typename T, int S>
struct fixed {
  static_assert(std::is_integral<T>::value && std::is_signed<T>::value, "a signed integer");
  using raw_type = T;
  static constexpr int SHIFT = S;
  T raw;

  fixed() = default;  // (not initialized, like an int)
  // (integers only: a float is not cut down to one on the way)
  template <typename I, typename = std::enable_if_t<std::is_integral<I>::value>>
  constexpr fixed(I v) : raw(detail::fit<T>((int64_t)v * ((int64_t)1 << S))) {}
  explicit constexpr fixed(float v)
      : raw(detail::fit<T>((int64_t)(v * (float)((int64_t)1 << S) + (v < 0 ? -0.5f : 0.5f)))) {}
  // From another format: the fraction bits are shifted, the rest must fit
  template <typename T2, int S2>
  explicit constexpr fixed(fixed<T2, S2> o)
      : raw(S2 >= S ? detail::fit<T>((int64_t)(o.raw >> (S2 >= S ? S2 - S : 0)))
                    : detail::fit<T>((int64_t)o.raw * ((int64_t)1 << (S >= S2 ? S - S2 : 0)))) {}
  static constexpr fixed fromRaw(T r) {
    fixed f{};
    f.raw = r;
    return f;
  }
  template <typename F>
  constexpr F to() const { return F(*this); }

  constexpr float toFloat() const { return (float)raw * (1.0f / (float)((int64_t)1 << S)); }
  constexpr int toInt() const { return (int)(raw >> S); }  // towards minus infinity

  constexpr fixed operator-() const { return fromRaw((T)-raw); }
#if SHAPOGFX_FIXED_CHECK
  constexpr fixed operator+(fixed o) const {
    return fromRaw(sizeof(T) <= 4 ? detail::fit<T>((int64_t)raw + o.raw) : (T)(raw + o.raw));
  }
  constexpr fixed operator-(fixed o) const {
    return fromRaw(sizeof(T) <= 4 ? detail::fit<T>((int64_t)raw - o.raw) : (T)(raw - o.raw));
  }
#else
  constexpr fixed operator+(fixed o) const { return fromRaw((T)(raw + o.raw)); }
  constexpr fixed operator-(fixed o) const { return fromRaw((T)(raw - o.raw)); }
#endif
  constexpr fixed operator*(fixed o) const {
    if (sizeof(T) <= 4) return fromRaw(detail::fit<T>(detail::mulWide32((int32_t)raw, (int32_t)o.raw) >> S));
    return fromRaw((T)((raw * o.raw) >> S));
  }
  constexpr fixed operator/(fixed o) const {
    if (sizeof(T) <= 4 && S <= 16) return fromRaw((T)detail::divShift((int32_t)raw, (int32_t)o.raw, S));
    if (o.raw == 0) return fromRaw(0);
    return fromRaw(detail::fit<T>(((int64_t)raw * ((int64_t)1 << S)) / o.raw));
  }
  template <typename I, typename = std::enable_if_t<std::is_integral<I>::value>>
  constexpr fixed operator/(I n) const { return fromRaw((T)(raw / n)); }
  constexpr fixed operator<<(int n) const { return fromRaw((T)(raw << n)); }
  constexpr fixed operator>>(int n) const { return fromRaw((T)(raw >> n)); }
  fixed &operator+=(fixed o) { return raw += o.raw, *this; }
  fixed &operator-=(fixed o) { return raw -= o.raw, *this; }
  fixed &operator*=(fixed o) { return *this = *this * o; }
  fixed &operator/=(fixed o) { return *this = *this / o; }
  constexpr bool operator==(fixed o) const { return raw == o.raw; }
  constexpr bool operator!=(fixed o) const { return raw != o.raw; }
  constexpr bool operator<(fixed o) const { return raw < o.raw; }
  constexpr bool operator<=(fixed o) const { return raw <= o.raw; }
  constexpr bool operator>(fixed o) const { return raw > o.raw; }
  constexpr bool operator>=(fixed o) const { return raw >= o.raw; }
};

// Whole numbers on either side (a plain 32-bit multiply, no shift)
#define SHAPOGFX_FIXED_INT \
  template <typename T, int S, typename I, typename = std::enable_if_t<std::is_integral<I>::value>>
SHAPOGFX_FIXED_INT constexpr fixed<T, S> operator*(fixed<T, S> a, I n) {
  return fixed<T, S>::fromRaw(sizeof(T) <= 4 ? detail::fit<T>((int64_t)a.raw * n) : (T)(a.raw * n));
}
SHAPOGFX_FIXED_INT constexpr fixed<T, S> operator*(I n, fixed<T, S> a) { return a * n; }
SHAPOGFX_FIXED_INT constexpr fixed<T, S> operator+(I n, fixed<T, S> a) { return fixed<T, S>(n) + a; }
SHAPOGFX_FIXED_INT constexpr fixed<T, S> operator-(I n, fixed<T, S> a) { return fixed<T, S>(n) - a; }
SHAPOGFX_FIXED_INT constexpr fixed<T, S> operator/(I n, fixed<T, S> a) { return fixed<T, S>(n) / a; }
SHAPOGFX_FIXED_INT constexpr bool operator==(I n, fixed<T, S> a) { return fixed<T, S>(n) == a; }
SHAPOGFX_FIXED_INT constexpr bool operator!=(I n, fixed<T, S> a) { return fixed<T, S>(n) != a; }
SHAPOGFX_FIXED_INT constexpr bool operator<(I n, fixed<T, S> a) { return fixed<T, S>(n) < a; }
SHAPOGFX_FIXED_INT constexpr bool operator>(I n, fixed<T, S> a) { return fixed<T, S>(n) > a; }
SHAPOGFX_FIXED_INT constexpr bool operator<=(I n, fixed<T, S> a) { return fixed<T, S>(n) <= a; }
SHAPOGFX_FIXED_INT constexpr bool operator>=(I n, fixed<T, S> a) { return fixed<T, S>(n) >= a; }
#undef SHAPOGFX_FIXED_INT

// The exact product of two 32-bit formats
template <int SA, int SB>
constexpr fixed<int64_t, SA + SB> mulWide(fixed<int32_t, SA> a, fixed<int32_t, SB> b) {
  return fixed<int64_t, SA + SB>::fromRaw(detail::mulWide32(a.raw, b.raw));
}

template <typename T, int S>
constexpr fixed<T, S> absolute(fixed<T, S> a) { return a.raw < 0 ? -a : a; }
template <typename T, int S>
constexpr fixed<T, S> clamp(fixed<T, S> v, fixed<T, S> lo, fixed<T, S> hi) { return v < lo ? lo : (v > hi ? hi : v); }
template <typename T, int S>
constexpr fixed<T, S> clamp01(fixed<T, S> v) {
  return fixed<T, S>::fromRaw(v.raw < 0 ? (T)0 : (v.raw > ((T)1 << S) ? (T)((T)1 << S) : v.raw));
}
template <typename T, int S>
constexpr fixed<T, S> lerp(fixed<T, S> a, fixed<T, S> b, fixed<T, S> t) { return a + (b - a) * t; }
// The whole number below, and the nearest (halves away from zero)
template <typename T, int S>
constexpr int floorInt(fixed<T, S> a) { return a.toInt(); }
template <typename T, int S>
constexpr int roundInt(fixed<T, S> a) {
  return a.raw < 0 ? -(int)((((T)1 << (S - 1)) - a.raw) >> S) : (int)((a.raw + ((T)1 << (S - 1))) >> S);
}

// The square root, to 16 significant bits; 0 for a negative number
template <int S>
constexpr fixed<int32_t, S> squareRoot(fixed<int32_t, S> a) {
  if (a.raw <= 0) return fixed<int32_t, S>::fromRaw(0);
  return fixed<int32_t, S>::fromRaw((int32_t)detail::isqrt64((uint64_t)a.raw << S));
}
// 1 / sqrt(a), limited to the range; 0 for a <= 0
template <int S>
constexpr fixed<int32_t, S> inverseSqrt(fixed<int32_t, S> a) {
  if (a.raw <= 0) return fixed<int32_t, S>::fromRaw(0);
  return fixed<int32_t, S>(1) / squareRoot(a);
}

using fixed16q16 = fixed<int32_t, 16>;  // +-32768, steps of 1/65536
using fixed8q24 = fixed<int32_t, 24>;
using fixed14q18 = fixed<int32_t, 18>;
using fixed2q30 = fixed<int32_t, 30>;

}  // namespace shapoco::gfx2d

#endif
