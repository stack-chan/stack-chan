#ifndef SHAPOGFX_COMMON_PIE_HPP
#define SHAPOGFX_COMMON_PIE_HPP

// Row kernels on the PIE (Processor Instruction Extensions: the 128-bit SIMD
// unit of the ESP32-S3 and the ESP32-P4), shared by the 2D and the 3D
// renderer (internal; included by src/*.cpp only).
//
// SHAPOGFX_PIE: 1 uses them, 0 compiles the portable code alone. On by
// default on both targets (detected by arch_detect.hpp); define it as 0 to
// compare, or when the drawing calls run in an interrupt handler, where the
// extension must not be used.
//
// Every kernel computes the same pixels as the portable code it replaces.
// Eight 16-bit pixels at a time: the target row is read and written in
// aligned 16-byte blocks, the source rows (sprites, texels, colors) through
// the unaligned loads of the extension, and the pixels of a partial block at
// either end of a span go through a small aligned buffer, so that no byte
// outside the span is written and no 16-byte block that holds none of the
// span's bytes is read.
//
// The two chips differ in the mnemonics (ee.* on the Xtensa S3, esp.* on the
// RISC-V P4), in the names of the adds, in how the shift register SAR is
// written and in which registers may address memory; the PIE_* macros below
// hide that. Both multiply 16-bit lanes into a 32-bit product shifted right
// by SAR, and the kernels keep SAR at 11 and use the multiply for their
// shifts too (a shift right by k is a multiply by 2^(11 - k), a shift left
// by k one by 2^(11 + k) as long as that fits a lane); a statement that
// depends on SAR writes it first, as on the S3 it is the core's shift amount
// register, which the compiled code around the statement may set. The S3's
// adds saturate at the signed 16-bit range, so every sum a kernel forms
// stays below 2^15.
//
// The constants of a kernel are read in order from a small table by
// vldbc.16.ip (a broadcast load that steps its pointer), so that a body of
// fixed instructions has no immediate operands and the few constants that
// depend on the arguments are written into the table per call.
//
// A blend is d + ((s - d) * a) >> 6 per channel, which is exactly the
// (d * (64 - a) + s * a) >> 6 of pixel.hpp: red and blue as 5-bit values
// (the sum fits a lane, the product a 32-bit lane), green in place at bit
// 5, where the shifted product carries the fraction of the channel's
// quotient in its low 5 bits, which are masked off (floor(y / 2) & ~31 ==
// 32 * floor(y / 64)).

#include <stdint.h>

#include "arch_detect.hpp"

#ifndef SHAPOGFX_PIE
#if (defined(SHAPOGFX_ARCH_ESP32S3) && defined(__XTENSA__)) || \
    (defined(SHAPOGFX_ARCH_ESP32P4) && defined(__riscv))
#define SHAPOGFX_PIE 1
#else
#define SHAPOGFX_PIE 0
#endif
#endif

#if SHAPOGFX_PIE

#if defined(SHAPOGFX_ARCH_ESP32S3)
#define PIE_ASM_HEAD
#define PIE_ASM_TAIL
#define PIE_OP(op) "ee." op "\n\t"
#define PIE_VADD16 "vadds.s16"
#define PIE_VSUB16 "vsubs.s16"
// Any address register serves the memory instructions: the operands are
// used as they are
#define PIE_RC "%[c]"
#define PIE_RS "%[s]"
#define PIE_RD "%[d]"
#define PIE_RO "%[o]"
#define PIE_RB "%[b]"
#define PIE_RL "%[l]"
#define PIE_RF "%[f]"
#define PIE_IN(reg, op)
#define PIE_OUT(reg, op)
#define PIE_CLOBBER "memory"
// SAR is the core's shift amount register (see above)
#define PIE_SAR "wsr.sar %[sar]\n\t"
#else
#define PIE_ASM_HEAD ".option push\n\t.option arch, +xespv2p2\n\t"
#define PIE_ASM_TAIL ".option pop\n\t"
#define PIE_OP(op) "esp." op "\n\t"
#define PIE_VADD16 "vadd.s16"
#define PIE_VSUB16 "vsub.s16"
// The memory instructions of the P4's extension address through x8..x15 and
// x24..x31 only, so a statement copies its pointer operands into fixed
// registers of that range first (PIE_IN), copies a stepped one back after
// (PIE_OUT) and declares them clobbered: a2 constants, a3 target (load) /
// mask colors, a4 target (store), a5 source / mask byte, t3 SAR. (A
// register variable bound to one of them is not reliable across the
// surrounding code: GCC guarantees it for the operand alone.)
#define PIE_RC "a2"
#define PIE_RS "a5"
#define PIE_RD "a3"
#define PIE_RO "a4"
#define PIE_RB "a5"
#define PIE_RL "a2"
#define PIE_RF "a3"
#define PIE_IN(reg, op) "mv " reg ", %[" op "]\n\t"
#define PIE_OUT(reg, op) "mv %[" op "], " reg "\n\t"
#define PIE_CLOBBER "memory", "a2", "a3", "a4", "a5", "t3"
#define PIE_SAR "li t3, 11\n\tesp.movx.w.sar t3\n\t"
#endif

// An asm statement of PIE instructions: the body is one string of PIE_OP()
// lines, the operand lists follow as usual
#define PIE_ASM(body, ...) \
  __asm__ volatile(PIE_ASM_HEAD body PIE_ASM_TAIL : __VA_ARGS__)

// The shift amount a body passes as [sar] (the S3 reads it; the P4 writes
// the constant itself) and the pointer to a kernel's constants
#define PIE_SAR11(name) const uint32_t name = 11
#define PIE_CONSTS(name, table) const uint16_t *name = (table)

namespace shapoco::pie {

static constexpr int LANES = 8;  // 16-bit pixels per 128-bit block

// The constants of a kernel (see above)
struct alignas(16) Consts {
  uint16_t v[40];
};

// Aligned block of 8 pixels, for the partial blocks at the ends of a span
struct alignas(16) Block {
  uint16_t px[LANES];
};
struct alignas(16) Block32 {
  uint32_t v[LANES];
};

// ---------------------------------------------------------------------------
// Register conventions of the kernels
//
//   q0  source block (8 pixels, or what the kernel says)
//   q1  target block in native (unswapped) RGB565
//   q4  result block in native RGB565
//   q2, q3, q5, q6, q7  scratch
//
// SWAP = 1 for an RGB565_SWAPPED row: the byte swap of a block is a split
// into even and odd bytes and the interleave the other way round, as the
// extension has no byte swap.

// The target block at %[d] into q1 (q7 scratch)
#define PIE_LOAD_D_0 PIE_OP("vld.128.ip q1, " PIE_RD ", 0")
#define PIE_LOAD_D_1                 \
  PIE_OP("vld.128.ip q1, " PIE_RD ", 0")   \
  PIE_OP("vunzip.8 q1, q7")          \
  PIE_OP("vzip.8 q7, q1")            \
  PIE_OP("orq q1, q7, q7")
// q4 to the block at %[o], stepping %[o] (q0 scratch)
#define PIE_STORE_O_0 PIE_OP("vst.128.ip q4, " PIE_RO ", 16")
#define PIE_STORE_O_1                \
  PIE_OP("vunzip.8 q4, q0")          \
  PIE_OP("vzip.8 q0, q4")            \
  PIE_OP("vst.128.ip q0, " PIE_RO ", 16")
// q0 byte-swapped in place (q7 scratch)
#define PIE_SWAP_Q0                  \
  PIE_OP("vunzip.8 q0, q7")          \
  PIE_OP("vzip.8 q7, q0")            \
  PIE_OP("orq q0, q7, q7")

template <bool SWAP>
static inline void loadDst(const uint16_t *d) {
  const uint16_t * dp = d;
  if constexpr (SWAP) {
    PIE_ASM(PIE_IN(PIE_RD, "d") PIE_LOAD_D_1, : [d] "r"(dp) : PIE_CLOBBER);
  } else {
    PIE_ASM(PIE_IN(PIE_RD, "d") PIE_LOAD_D_0, : [d] "r"(dp) : PIE_CLOBBER);
  }
}
template <bool SWAP>
static inline void storeOut(uint16_t *&o) {
  uint16_t * op = o;
  if constexpr (SWAP) {
    PIE_ASM(PIE_IN(PIE_RO, "o") PIE_STORE_O_1 PIE_OUT(PIE_RO, "o"), [o] "+r"(op) : : PIE_CLOBBER);
  } else {
    PIE_ASM(PIE_IN(PIE_RO, "o") PIE_STORE_O_0 PIE_OUT(PIE_RO, "o"), [o] "+r"(op) : : PIE_CLOBBER);
  }
  o = op;
}

// 8 source pixels from the aligned block `b` into q0
static inline void loadSrcAligned(const uint16_t *b) {
  const uint16_t * sp = b;
  PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("vld.128.ip q0, " PIE_RS ", 0"), : [s] "r"(sp) : PIE_CLOBBER);
}
// 8 source pixels at `s` (any alignment) into q0, stepping s. The two
// aligned blocks around them are loaded and the 16 bytes extracted; with s
// aligned the second block, which could lie beyond the source, is not read.
static inline void loadSrc(const uint16_t *&s) {
  const uint16_t * sp = s;
  if (((uintptr_t)s & 15u) == 0) {
    PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("vld.128.ip q0, " PIE_RS ", 16") PIE_OUT(PIE_RS, "s"), [s] "+r"(sp) : : PIE_CLOBBER);
  } else {
    PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("ld.128.usar.ip q5, " PIE_RS ", 16") PIE_OP("vld.128.ip q6, " PIE_RS ", 0")
                PIE_OP("src.q q0, q5, q6") PIE_OUT(PIE_RS, "s"),
            [s] "+r"(sp) : : PIE_CLOBBER);
  }
  s = sp;
}
// 8 32-bit values (Colors) at `s` into q0 (the first four) and q2 (the
// other four), stepping s. Same reading rule as loadSrc().
static inline void loadSrc32(const uint32_t *&s) {
  const uint32_t * sp = s;
  if (((uintptr_t)s & 15u) == 0) {
    PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("vld.128.ip q0, " PIE_RS ", 16") PIE_OP("vld.128.ip q2, " PIE_RS ", 16") PIE_OUT(PIE_RS, "s"),
            [s] "+r"(sp) : : PIE_CLOBBER);
  } else {
    PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("ld.128.usar.ip q5, " PIE_RS ", 16") PIE_OP("ld.128.usar.ip q6, " PIE_RS ", 16")
                PIE_OP("src.q q0, q5, q6") PIE_OP("vld.128.ip q7, " PIE_RS ", 0")
                    PIE_OP("src.q q2, q6, q7") PIE_OUT(PIE_RS, "s"),
            [s] "+r"(sp) : : PIE_CLOBBER);
  }
  s = sp;
}
static inline void loadSrc32Aligned(const uint32_t *b) {
  const uint32_t * sp = b;
  PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("vld.128.ip q0, " PIE_RS ", 16") PIE_OP("vld.128.ip q2, " PIE_RS ", 0") PIE_OUT(PIE_RS, "s"),
          [s] "+r"(sp) : : PIE_CLOBBER);
}

// Store lanes [lo, hi) of `b` into the target block `dst` (GCC would
// warn about the pointer below the span's start it sees here)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
static inline void storeLanes(uint16_t *dst, const Block &b, int lo, int hi) {
  for (int i = lo; i < hi; i++) dst[i] = b.px[i];
}
#pragma GCC diagnostic pop

// Run `body(lo, hi)` over the blocks of the n pixels at `dst`: before it the
// target block is in q1 (READ), after it the result is taken from q4 and its
// lanes [lo, hi) stored, the ones outside the span (of the first and the
// last block) left as they are. The body loads its source into q0.
template <bool SWAP, bool READ, typename Body>
static inline void forRow(uint16_t *dst, int n, Body &&body) {
  const int head = (int)(((uintptr_t)dst >> 1) & (LANES - 1));
  uint16_t *d = dst - head;  // the aligned block
  if (head != 0 || n < LANES) {
    Block out;
    const int hi = head + n < LANES ? head + n : LANES;
    if (READ) loadDst<SWAP>(d);
    body(head, hi);
    uint16_t *o = out.px;
    storeOut<SWAP>(o);
    storeLanes(d, out, head, hi);
    n -= hi - head;
    d += LANES;
  }
  while (n >= LANES) {
    if (READ) loadDst<SWAP>(d);
    body(0, LANES);
    storeOut<SWAP>(d);
    n -= LANES;
  }
  if (n > 0) {
    Block out;
    if (READ) loadDst<SWAP>(d);
    body(0, n);
    uint16_t *o = out.px;
    storeOut<SWAP>(o);
    storeLanes(d, out, 0, n);
  }
}

// The source pixels of one block into q0 from the 16-bit row `src`: the
// lanes [lo, hi) of a partial block through an aligned buffer; steps src
static inline void loadSrcLanes(const uint16_t *&src, int lo, int hi) {
  if (hi - lo == LANES) {
    loadSrc(src);
  } else {
    Block b;
    for (int i = lo; i < hi; i++) b.px[i] = src[i - lo];
    loadSrcAligned(b.px);
    src += hi - lo;
  }
}
static inline void loadSrc32Lanes(const uint32_t *&src, int lo, int hi) {
  if (hi - lo == LANES) {
    loadSrc32(src);
  } else {
    Block32 b;
    for (int i = lo; i < hi; i++) b.v[i] = src[i - lo];
    loadSrc32Aligned(b.v);
    src += hi - lo;
  }
}

// The channels of the target block q1: r5 → q6, g6 << 5 → q7, b5 → q1.
// Constants: 1, 0x07E0, 31.
#define PIE_D_CHANNELS                                    \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 1: >> 11 */        \
  PIE_OP("vmul.u16 q6, q1, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0x07E0 */          \
  PIE_OP("andq q7, q1, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 31 */              \
  PIE_OP("andq q1, q1, q3")
#define PIE_D_CHANNELS_CONSTS(p) \
  *p++ = 1;                      \
  *p++ = 0x07E0;                 \
  *p++ = 31;

// d + ((s - d) * a32 >> 11) per channel (see the top of the file) and the
// packing into q4. Source channels in q4 (r5), q5 (g6 << 5), q0 (b5), the
// opacity x 32 in every lane of q2. Constants: 0xFFE0.
#define PIE_LERP_PACK                                     \
  PIE_OP(PIE_VSUB16 " q4, q4, q6")                        \
  PIE_OP("vmul.s16 q4, q4, q2")                           \
  PIE_OP(PIE_VADD16 " q4, q4, q6")                        \
  PIE_OP(PIE_VSUB16 " q5, q5, q7")                        \
  PIE_OP("vmul.s16 q5, q5, q2")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFFE0 */          \
  PIE_OP("andq q5, q5, q3")                               \
  PIE_OP(PIE_VADD16 " q5, q5, q7")                        \
  PIE_OP(PIE_VSUB16 " q0, q0, q1")                        \
  PIE_OP("vmul.s16 q0, q0, q2")                           \
  PIE_OP(PIE_VADD16 " q0, q0, q1")                        \
  PIE_OP("vsl.32 q4, q4")                                 \
  PIE_OP("orq q4, q4, q5")                                \
  PIE_OP("orq q4, q4, q0")
#define PIE_LERP_PACK_CONSTS(p) *p++ = 0xFFE0;

// (r5 << 11) | (g6 << 5) | b5 from q4 (r5), q5 (g6), q0 (b5) into q4.
// Constants: 4096, 32768.
#define PIE_PACK_565                                      \
  PIE_OP("vsl.32 q4, q4")                                 \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 4096: x 2 */       \
  PIE_OP("vmul.u16 q5, q5, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 32768: x 16 */     \
  PIE_OP("vmul.u16 q5, q5, q3")                           \
  PIE_OP("orq q4, q4, q5")                                \
  PIE_OP("orq q4, q4, q0")
#define PIE_PACK_565_CONSTS(p) \
  *p++ = 4096;                 \
  *p++ = 32768;

// The channels of the ARGB4444 block q0 as r5 → q4, g6 → q5, b5 → q0,
// expanded as rgb444ToRgb565() does ((x << 1) | (x >> 3) is x * 17 >> 3).
// Constants: 8, 128, 15, 4352, 8704.
#define PIE_ARGB_CHANNELS                                 \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 8: >> 8 */         \
  PIE_OP("vmul.u16 q4, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 128: >> 4 */       \
  PIE_OP("vmul.u16 q5, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 15 */              \
  PIE_OP("andq q4, q4, q3")                               \
  PIE_OP("andq q5, q5, q3")                               \
  PIE_OP("andq q0, q0, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 4352: x 17 >> 3 */ \
  PIE_OP("vmul.u16 q4, q4, q3")                           \
  PIE_OP("vmul.u16 q0, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 8704: x 17 >> 2 */ \
  PIE_OP("vmul.u16 q5, q5, q3")
#define PIE_ARGB_CHANNELS_CONSTS(p) \
  *p++ = 8;                         \
  *p++ = 128;                       \
  *p++ = 15;                        \
  *p++ = 4352;                      \
  *p++ = 8704;

// The channels of the RGB565 block q0 as r5 → q4, g6 → q5, b5 → q0.
// Constants: 1, 64, 63, 31.
#define PIE_565_CHANNELS                                  \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 1: >> 11 */        \
  PIE_OP("vmul.u16 q4, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 64: >> 5 */        \
  PIE_OP("vmul.u16 q5, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 63 */              \
  PIE_OP("andq q5, q5, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 31 */              \
  PIE_OP("andq q0, q0, q3")
#define PIE_565_CHANNELS_CONSTS(p) \
  *p++ = 1;                        \
  *p++ = 64;                       \
  *p++ = 63;                       \
  *p++ = 31;

// g6 (q5) << 5 in place. Constants: 4096, 32768.
#define PIE_G_UP                                          \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 4096: x 2 */       \
  PIE_OP("vmul.u16 q5, q5, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 32768: x 16 */     \
  PIE_OP("vmul.u16 q5, q5, q3")
#define PIE_G_UP_CONSTS(p) \
  *p++ = 4096;             \
  *p++ = 32768;

// The source channels q4 / q5 / q0 (5, 6, 5 bits) modulated by a color:
// (c8 + 1) * x >> 8 as x * (8 * (c8 + 1)) >> 11, like rasterLoop() in
// gfx3d.cpp. Constants: cr, cg, cb (8 x (c8 + 1) each; written per block
// by a smoothly shaded span).
#define PIE_MODULATE                                      \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* cr */              \
  PIE_OP("vmul.u16 q4, q4, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* cg */              \
  PIE_OP("vmul.u16 q5, q5, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* cb */              \
  PIE_OP("vmul.u16 q0, q0, q3")

// The 6-bit opacity x 32 of the ARGB4444 block q0 under alphaMul into q2:
// a32 = ((((a4 * alphaMul) >> 4) + 8) >> 4) << 5, the 10-bit opacity of
// argbAlpha1024() rounded to 6 bits as blendWeight64<10>() does. KEYED:
// lanes equal to the key get 0. Constants: 0xF000, 2, alphaMul x 32, 8,
// 0xFFF0, 4096, [key].
#define PIE_ARGB_ALPHA(KEYED)                             \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xF000 */          \
  PIE_OP("andq q2, q0, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 2: a4 x 4 */       \
  PIE_OP("vmul.u16 q2, q2, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* alphaMul x 32 */   \
  PIE_OP("vmul.u16 q2, q2, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 8 */               \
  PIE_OP(PIE_VADD16 " q2, q2, q3")                        \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFFF0 */          \
  PIE_OP("andq q2, q2, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 4096: x 2 */       \
  PIE_OP("vmul.u16 q2, q2, q3")                           \
  PIE_KEY_##KEYED
#define PIE_KEY_0
#define PIE_KEY_1                                         \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* key */             \
  PIE_OP("vcmp.eq.s16 q3, q0, q3")                        \
  PIE_OP("notq q3, q3")                                   \
  PIE_OP("andq q2, q2, q3")
#define PIE_ARGB_ALPHA_CONSTS(p, alphaMul, KEYED, key) \
  *p++ = 0xF000;                                       \
  *p++ = 2;                                            \
  *p++ = (uint16_t)((alphaMul) * 32u);                 \
  *p++ = 8;                                            \
  *p++ = 0xFFF0;                                       \
  *p++ = 4096;                                         \
  if (KEYED) *p++ = (uint16_t)(key);

// ---------------------------------------------------------------------------
// Kernel: ARGB4444 pixels blended over an RGB565 row
//
// The same pixels as blendRowT<ARGB4444, RGB565*>() in images.cpp (and
// OpBlendArgb): the texel's alpha times `alphaMul` as the opacity, pixels
// equal to `key` skipped (KEYED). `src` need not be aligned.

#define PIE_BLEND_ARGB_BODY(KEYED) \
  PIE_SAR PIE_ARGB_ALPHA(KEYED) PIE_ARGB_CHANNELS PIE_G_UP PIE_D_CHANNELS PIE_LERP_PACK

template <bool SWAP, bool KEYED>
static void blendArgbRow(uint16_t *dst, const uint16_t *src, int n,
                         uint32_t alphaMul, uint32_t key) {
  Consts k;
  uint16_t *p = k.v;
  PIE_ARGB_ALPHA_CONSTS(p, alphaMul, KEYED, key)
  PIE_ARGB_CHANNELS_CONSTS(p)
  PIE_G_UP_CONSTS(p)
  PIE_D_CHANNELS_CONSTS(p)
  PIE_LERP_PACK_CONSTS(p)
  forRow<SWAP, true>(dst, n, [&](int lo, int hi) {
    loadSrcLanes(src, lo, hi);
    PIE_CONSTS(c, k.v);
    PIE_SAR11(sar);
    if constexpr (KEYED) {
      PIE_ASM(PIE_IN(PIE_RC, "c") PIE_BLEND_ARGB_BODY(1) PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
    } else {
      PIE_ASM(PIE_IN(PIE_RC, "c") PIE_BLEND_ARGB_BODY(0) PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
    }
  });
}

// ---------------------------------------------------------------------------
// Kernel: one RGB565 color blended over a row with an opacity (fillSpanT()
// with PaintOp::BLEND): d + ((s - d) * a) >> 6 per channel

#define PIE_BLEND_CONST_BODY                              \
  PIE_SAR                                                 \
  PIE_OP("vldbc.16.ip q4, " PIE_RC ", 2") /* sr5 */             \
  PIE_OP("vldbc.16.ip q5, " PIE_RC ", 2") /* sg6 << 5 */        \
  PIE_OP("vldbc.16.ip q0, " PIE_RC ", 2") /* sb5 */             \
  PIE_OP("vldbc.16.ip q2, " PIE_RC ", 2") /* a64 x 32 */        \
  PIE_D_CHANNELS PIE_LERP_PACK

template <bool SWAP>
static void blendConstRow(uint16_t *dst, int n, uint32_t s565, uint32_t a64) {
  Consts k;
  uint16_t *p = k.v;
  *p++ = (uint16_t)(s565 >> 11);
  *p++ = (uint16_t)(s565 & 0x07E0u);
  *p++ = (uint16_t)(s565 & 31u);
  *p++ = (uint16_t)(a64 << 5);
  PIE_D_CHANNELS_CONSTS(p)
  PIE_LERP_PACK_CONSTS(p)
  forRow<SWAP, true>(dst, n, [&](int, int) {
    PIE_CONSTS(c, k.v);
    PIE_SAR11(sar);
    PIE_ASM(PIE_IN(PIE_RC, "c") PIE_BLEND_CONST_BODY PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
  });
}

// ---------------------------------------------------------------------------
// Kernel: one RGB565 color added to a row with saturation per channel
// (fillSpanT() with PaintOp::ADD: addSaturateRgb565())

#define PIE_ADD_CONST_BODY                                \
  PIE_SAR                                                 \
  PIE_D_CHANNELS                                          \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* sr5 */             \
  PIE_OP(PIE_VADD16 " q4, q6, q3")                        \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* sg6 << 5 */        \
  PIE_OP(PIE_VADD16 " q5, q7, q3")                        \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* sb5 */             \
  PIE_OP(PIE_VADD16 " q0, q1, q3")                        \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 31 */              \
  PIE_OP("vmin.s16 q4, q4, q3")                           \
  PIE_OP("vmin.s16 q0, q0, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0x07E0 */          \
  PIE_OP("vmin.s16 q5, q5, q3")                           \
  PIE_OP("vsl.32 q4, q4")                                 \
  PIE_OP("orq q4, q4, q5")                                \
  PIE_OP("orq q4, q4, q0")

template <bool SWAP>
static void addConstRow(uint16_t *dst, int n, uint32_t s565) {
  Consts k;
  uint16_t *p = k.v;
  PIE_D_CHANNELS_CONSTS(p)
  *p++ = (uint16_t)(s565 >> 11);
  *p++ = (uint16_t)(s565 & 0x07E0u);
  *p++ = (uint16_t)(s565 & 31u);
  *p++ = 31;
  *p++ = 0x07E0;
  forRow<SWAP, true>(dst, n, [&](int, int) {
    PIE_CONSTS(c, k.v);
    PIE_SAR11(sar);
    PIE_ASM(PIE_IN(PIE_RC, "c") PIE_ADD_CONST_BODY PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
  });
}

// ---------------------------------------------------------------------------
// Kernel: Colors (ARGB8888) blended over an RGB565 row with their alpha x
// an opacity (writeColorsT() with WriteMode::ALPHA): the pixel's alpha as
// alpha255To64(), times opacity64 >> 6, the color truncated to 5/6/5

// alpha255To64(a) = ((a * 64 + 127) * 0x8081) >> 23 = floor((a * 64 + 127)
// / 255) = ((a * 64 + 128) * 257) >> 16 for a < 256; here as
// (((a * 64 + 128) * 257) >> 11) & ~31, which is that x 32. Constants:
// 0xFF, 256, 0xFF00, 512, 128, 257, 0xFFE0, opacity64 x 32, 0xFFE0,
// 0xFC00, 64, 0xFF, 256.
#define PIE_COLORS_BODY                                   \
  PIE_SAR                                                 \
  PIE_OP("vunzip.16 q0, q2") /* q0: g b, q2: a r */       \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFF */            \
  PIE_OP("andq q4, q2, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 256: >> 3 */       \
  PIE_OP("vmul.u16 q4, q4, q3") /* r5 */                  \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFF00 */          \
  PIE_OP("andq q6, q2, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 512: >> 2 */       \
  PIE_OP("vmul.u16 q6, q6, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 128 */             \
  PIE_OP(PIE_VADD16 " q6, q6, q3")                        \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 257 */             \
  PIE_OP("vmul.u16 q6, q6, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFFE0 */          \
  PIE_OP("andq q6, q6, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* opacity64 x 32 */  \
  PIE_OP("vmul.u16 q6, q6, q3")                           \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFFE0 */          \
  PIE_OP("andq q2, q6, q3") /* a32 */                     \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFC00 */          \
  PIE_OP("andq q5, q0, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 64: >> 5 */        \
  PIE_OP("vmul.u16 q5, q5, q3") /* g6 << 5 */             \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xFF */            \
  PIE_OP("andq q0, q0, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 256: >> 3 */       \
  PIE_OP("vmul.u16 q0, q0, q3") /* b5 */                  \
  PIE_D_CHANNELS PIE_LERP_PACK

template <bool SWAP>
static void blendColorsRow(uint16_t *dst, const uint32_t *src, int n,
                           uint32_t opacity64) {
  Consts k;
  uint16_t *p = k.v;
  *p++ = 0xFF;
  *p++ = 256;
  *p++ = 0xFF00;
  *p++ = 512;
  *p++ = 128;
  *p++ = 257;
  *p++ = 0xFFE0;
  *p++ = (uint16_t)(opacity64 << 5);
  *p++ = 0xFFE0;
  *p++ = 0xFC00;
  *p++ = 64;
  *p++ = 0xFF;
  *p++ = 256;
  PIE_D_CHANNELS_CONSTS(p)
  PIE_LERP_PACK_CONSTS(p)
  forRow<SWAP, true>(dst, n, [&](int lo, int hi) {
    loadSrc32Lanes(src, lo, hi);
    PIE_CONSTS(c, k.v);
    PIE_SAR11(sar);
    PIE_ASM(PIE_IN(PIE_RC, "c") PIE_COLORS_BODY PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
  });
}

// ---------------------------------------------------------------------------
// Kernel: 1-bit mask rows (GRAY1 images, glyphs): the pixels under set bits
// in `fg`, the others in `bg` (BG) or left as they are. Bit i of the mask
// is bit (7 - i % 8) of byte i / 8; `bit0` is the bit of the first pixel.
// The bits of a block are gathered as one byte (lane 0 = bit 7) and
// compared against the bit of each lane.

struct alignas(16) LaneBits {
  uint16_t v[LANES];
};
static const LaneBits LANE_BITS = {{0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1}};

// %[b]: the byte of bits, %[l]: LANE_BITS → q2 = all ones where set
#define PIE_MASK_BITS                                     \
  PIE_OP("vldbc.8.ip q2, " PIE_RB ", 0")                        \
  PIE_OP("vld.128.ip q3, " PIE_RL ", 0")                        \
  PIE_OP("andq q2, q2, q3")                               \
  PIE_OP("vcmp.eq.s16 q2, q2, q3")

template <bool SWAP, bool BG>
static void maskRow(uint16_t *dst, int n, const uint8_t *bits, uint32_t bit0,
                    uint32_t fg, uint32_t bg) {
  // Lane L of the current block is bit `base + L` (base may wrap below
  // bit0 for the head of the first block, whose lanes are never read)
  const int head = (int)(((uintptr_t)dst >> 1) & (LANES - 1));
  uint32_t base = bit0 - (uint32_t)head;
  Block k;
  k.px[0] = (uint16_t)fg;
  k.px[1] = (uint16_t)bg;
  forRow<SWAP, !BG>(dst, n, [&](int lo, int hi) {
    // The bits of lanes [lo, hi) as the byte's bits (7 - lo) .. (8 - hi)
    const uint32_t i = base + (uint32_t)lo;
    const unsigned cnt = (unsigned)(hi - lo), off = i & 7u;
    uint32_t v;
    if (off + cnt <= 8u) {
      v = (bits[i >> 3] >> (8u - off - cnt)) & ((1u << cnt) - 1u);
    } else {
      v = ((((uint32_t)bits[i >> 3] << 8) | bits[(i >> 3) + 1u]) >>
           (16u - off - cnt)) &
          ((1u << cnt) - 1u);
    }
    const uint8_t byte = (uint8_t)(v << (8 - hi));
    const uint8_t *bp = &byte;
    const uint8_t * b = bp;
    const uint16_t * l = LANE_BITS.v;
    const uint16_t * f = k.px;
    if constexpr (BG) {
      PIE_ASM(PIE_IN(PIE_RF, "f") PIE_IN(PIE_RB, "b") PIE_IN(PIE_RL, "l") PIE_MASK_BITS PIE_OP("vldbc.16.ip q4, " PIE_RF ", 2") PIE_OP("vldbc.16.ip q1, " PIE_RF ", 0")
                  PIE_OP("andq q4, q4, q2") PIE_OP("notq q2, q2") PIE_OP("andq q1, q1, q2")
                      PIE_OP("orq q4, q4, q1") PIE_OUT(PIE_RF, "f"),
              [f] "+r"(f) : [b] "r"(b), [l] "r"(l) : PIE_CLOBBER);
    } else {
      PIE_ASM(PIE_IN(PIE_RF, "f") PIE_IN(PIE_RB, "b") PIE_IN(PIE_RL, "l") PIE_MASK_BITS PIE_OP("vldbc.16.ip q4, " PIE_RF ", 2") PIE_OP("andq q4, q4, q2")
                  PIE_OP("notq q2, q2") PIE_OP("andq q1, q1, q2") PIE_OP("orq q4, q4, q1") PIE_OUT(PIE_RF, "f"),
              [f] "+r"(f) : [b] "r"(b), [l] "r"(l) : PIE_CLOBBER);
    }
    base += LANES;
  });
}

// ---------------------------------------------------------------------------
// Kernel: a row filled with one stored 16-bit value (fill16())

static inline void fillRow(uint16_t *dst, int n, uint16_t v) {
  const int head = (int)(((uintptr_t)dst >> 1) & (LANES - 1));
  int lead = head ? LANES - head : 0;
  if (lead > n) lead = n;
  for (int i = 0; i < lead; i++) *dst++ = v;
  n -= lead;
  if (n >= LANES) {
    const uint16_t vv = v;
    const uint16_t *vp = &vv;
    const uint16_t * s = vp;
    uint16_t * o = dst;
    PIE_ASM(PIE_IN(PIE_RS, "s") PIE_OP("vldbc.16.ip q4, " PIE_RS ", 0"), : [s] "r"(s) : PIE_CLOBBER);
    int blocks = n / LANES;
    for (; blocks >= 4; blocks -= 4) {
      PIE_ASM(PIE_IN(PIE_RO, "o") PIE_OP("vst.128.ip q4, " PIE_RO ", 16") PIE_OP("vst.128.ip q4, " PIE_RO ", 16")
                  PIE_OP("vst.128.ip q4, " PIE_RO ", 16") PIE_OP("vst.128.ip q4, " PIE_RO ", 16") PIE_OUT(PIE_RO, "o"),
              [o] "+r"(o) : : PIE_CLOBBER);
    }
    for (; blocks > 0; blocks--) {
      PIE_ASM(PIE_IN(PIE_RO, "o") PIE_OP("vst.128.ip q4, " PIE_RO ", 16") PIE_OUT(PIE_RO, "o"), [o] "+r"(o) : : PIE_CLOBBER);
    }
    dst = o;
    n &= LANES - 1;
  }
  for (int i = 0; i < n; i++) *dst++ = v;
}

// ---------------------------------------------------------------------------
// Kernels of the 3D rasterizer: a span of texels, gathered by the caller
// into an aligned buffer whose lane i is the pixel at dst[i] (see
// texelRowStart()), modulated by a color and written or blended. TEX:
//   RGB565     RGB565 texels (SWAP_TEX: stored byte-swapped), opaque
//   ARGB       ARGB4444 texels, blended with their alpha x alphaMul
//   ARGB_SKIP  ARGB4444 texels written where the alpha is not 0
// The color (cr, cg, cb: 8 x (c8 + 1) each) is given per block through the
// callback, so that a smoothly shaded span can step it.

enum class Tex { RGB565, ARGB, ARGB_SKIP };

// The first lane of the gather buffer that dst uses: the caller fills
// buf[texelRowStart(dst) + i] with the texel of pixel dst[i]
static inline int texelRowStart(const uint16_t *dst) {
  return (int)(((uintptr_t)dst >> 1) & (LANES - 1));
}

#define PIE_SWAP_TEX_0
#define PIE_SWAP_TEX_1 PIE_SWAP_Q0
#define PIE_TEX_565_BODY(SWAP_TEX) \
  PIE_SAR PIE_SWAP_TEX_##SWAP_TEX PIE_565_CHANNELS PIE_MODULATE PIE_PACK_565

#define PIE_TEX_ARGB_BODY \
  PIE_SAR PIE_ARGB_ALPHA(0) PIE_ARGB_CHANNELS PIE_MODULATE PIE_G_UP PIE_D_CHANNELS PIE_LERP_PACK

// Lanes with a4 == 0 take the target: q2 = all ones where a4 != 0
#define PIE_TEX_ARGB_SKIP_BODY                            \
  PIE_SAR                                                 \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0xF000 */          \
  PIE_OP("andq q2, q0, q3")                               \
  PIE_OP("vldbc.16.ip q3, " PIE_RC ", 2") /* 0 */               \
  PIE_OP("vcmp.eq.s16 q2, q2, q3")                        \
  PIE_OP("notq q2, q2")                                   \
  PIE_ARGB_CHANNELS PIE_MODULATE PIE_PACK_565             \
  PIE_OP("andq q4, q4, q2")                               \
  PIE_OP("notq q2, q2")                                   \
  PIE_OP("andq q1, q1, q2")                               \
  PIE_OP("orq q4, q4, q1")

// `color(count, cr, cg, cb)` is asked for the color of each block (8 x
// (c8 + 1) per channel) before the block is drawn, with its pixel count
template <bool SWAP, Tex TEX, bool SWAP_TEX, typename ColorFn>
static void texelRow(uint16_t *dst, const uint16_t *buf, int n,
                     uint32_t alphaMul, ColorFn &&color) {
  Consts k;
  uint16_t *p = k.v;
  uint16_t *mod;
  if constexpr (TEX == Tex::RGB565) {
    PIE_565_CHANNELS_CONSTS(p)
    mod = p;
    p += 3;
    PIE_PACK_565_CONSTS(p)
  } else if constexpr (TEX == Tex::ARGB) {
    PIE_ARGB_ALPHA_CONSTS(p, alphaMul, false, 0)
    PIE_ARGB_CHANNELS_CONSTS(p)
    mod = p;
    p += 3;
    PIE_G_UP_CONSTS(p)
    PIE_D_CHANNELS_CONSTS(p)
    PIE_LERP_PACK_CONSTS(p)
  } else {
    *p++ = 0xF000;
    *p++ = 0;
    PIE_ARGB_CHANNELS_CONSTS(p)
    mod = p;
    p += 3;
    PIE_PACK_565_CONSTS(p)
  }
  (void)alphaMul;
  constexpr bool READ = TEX != Tex::RGB565;
  forRow<SWAP, READ>(dst, n, [&](int lo, int hi) {
    uint32_t cr, cg, cb;
    color(hi - lo, cr, cg, cb);
    mod[0] = (uint16_t)cr;
    mod[1] = (uint16_t)cg;
    mod[2] = (uint16_t)cb;
    loadSrcAligned(buf);
    buf += LANES;
    PIE_CONSTS(c, k.v);
    PIE_SAR11(sar);
    if constexpr (TEX == Tex::RGB565) {
      if constexpr (SWAP_TEX) {
        PIE_ASM(PIE_IN(PIE_RC, "c") PIE_TEX_565_BODY(1) PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
      } else {
        PIE_ASM(PIE_IN(PIE_RC, "c") PIE_TEX_565_BODY(0) PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
      }
    } else if constexpr (TEX == Tex::ARGB) {
      PIE_ASM(PIE_IN(PIE_RC, "c") PIE_TEX_ARGB_BODY PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
    } else {
      PIE_ASM(PIE_IN(PIE_RC, "c") PIE_TEX_ARGB_SKIP_BODY PIE_OUT(PIE_RC, "c"), [c] "+r"(c) : [sar] "r"(sar) : PIE_CLOBBER);
    }
  });
}

}  // namespace shapoco::pie

#endif  // SHAPOGFX_PIE

#endif
