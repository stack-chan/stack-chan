// inflate(): a small decoder of raw DEFLATE streams (RFC 1951), after the
// canonical-code decoding of Mark Adler's puff.c: codes are decoded bit by
// bit from the counts of codes per length, which needs no lookup tables
// beyond the sorted symbols. The window is the output itself, so a stream is
// expanded in one call into one buffer.

#include "shapoco/gfx2d/compressed.hpp"

namespace shapoco::gfx2d {

namespace {

constexpr int MAX_BITS = 15;       // of a code
constexpr int MAX_LIT_CODES = 286; // literal / length codes
constexpr int MAX_DIST_CODES = 30;
constexpr int FIXED_LIT_CODES = 288;

struct State {
  const uint8_t *in;
  size_t inBytes, inPos;
  uint8_t *out;
  size_t outBytes, outPos;
  uint32_t bitBuf;
  int bitCount;
  bool failed;
};

// A canonical Huffman code: the number of codes of each length and the
// symbols ordered by code
struct Huffman {
  uint16_t count[MAX_BITS + 1];
  uint16_t *symbol;
};

uint32_t bits(State &s, int need) {
  while (s.bitCount < need) {
    if (s.inPos >= s.inBytes) {
      s.failed = true;
      return 0;
    }
    s.bitBuf |= (uint32_t)s.in[s.inPos++] << s.bitCount;
    s.bitCount += 8;
  }
  const uint32_t v = s.bitBuf & ((1u << need) - 1u);
  s.bitBuf >>= need;
  s.bitCount -= need;
  return v;
}

int decode(State &s, const Huffman &h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= MAX_BITS; len++) {
    code |= (int)bits(s, 1);
    if (s.failed) return -1;
    const int count = h.count[len];
    if (code - count < first) return h.symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  s.failed = true;  // ran out of codes
  return -1;
}

// Build the code of n symbols from their lengths. Returns 0 for a complete
// code, a negative number for an over-subscribed one, and the number of
// unused codes for an incomplete one.
int construct(Huffman &h, const uint8_t *length, int n) {
  for (int len = 0; len <= MAX_BITS; len++) h.count[len] = 0;
  for (int sym = 0; sym < n; sym++) h.count[length[sym]]++;
  if (h.count[0] == n) return 0;  // no codes: complete, but decode() fails
  int left = 1;
  for (int len = 1; len <= MAX_BITS; len++) {
    left <<= 1;
    left -= h.count[len];
    if (left < 0) return left;
  }
  uint16_t offs[MAX_BITS + 1];
  offs[1] = 0;
  for (int len = 1; len < MAX_BITS; len++) offs[len + 1] = (uint16_t)(offs[len] + h.count[len]);
  for (int sym = 0; sym < n; sym++) {
    if (length[sym] != 0) h.symbol[offs[length[sym]]++] = (uint16_t)sym;
  }
  return left;
}

// The literals, lengths and distances of a block, until its end code
void codes(State &s, const Huffman &lenCode, const Huffman &distCode) {
  static const uint16_t LEN_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const uint8_t LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const uint16_t DIST_BASE[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                         33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                         1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const uint8_t DIST_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  for (;;) {
    int symbol = decode(s, lenCode);
    if (s.failed) return;
    if (symbol < 256) {
      if (s.outPos >= s.outBytes) {
        s.failed = true;
        return;
      }
      s.out[s.outPos++] = (uint8_t)symbol;
    } else if (symbol == 256) {
      return;
    } else {
      symbol -= 257;
      if (symbol >= 29) {
        s.failed = true;
        return;
      }
      const size_t len = LEN_BASE[symbol] + bits(s, LEN_EXTRA[symbol]);
      symbol = decode(s, distCode);
      if (s.failed || symbol >= 30) {
        s.failed = true;
        return;
      }
      const size_t dist = DIST_BASE[symbol] + bits(s, DIST_EXTRA[symbol]);
      if (s.failed || dist > s.outPos || len > s.outBytes - s.outPos) {
        s.failed = true;
        return;
      }
      // (byte by byte: the ranges overlap when dist < len)
      const uint8_t *from = s.out + s.outPos - dist;
      uint8_t *to = s.out + s.outPos;
      for (size_t i = 0; i < len; i++) to[i] = from[i];
      s.outPos += len;
    }
  }
}

void storedBlock(State &s) {
  s.bitBuf = 0;
  s.bitCount = 0;
  if (s.inBytes - s.inPos < 4) {
    s.failed = true;
    return;
  }
  const uint32_t len = s.in[s.inPos] | ((uint32_t)s.in[s.inPos + 1] << 8);
  const uint32_t inv = s.in[s.inPos + 2] | ((uint32_t)s.in[s.inPos + 3] << 8);
  s.inPos += 4;
  if (len != (~inv & 0xFFFFu) || len > s.inBytes - s.inPos || len > s.outBytes - s.outPos) {
    s.failed = true;
    return;
  }
  for (uint32_t i = 0; i < len; i++) s.out[s.outPos + i] = s.in[s.inPos + i];
  s.inPos += len;
  s.outPos += len;
}

void fixedBlock(State &s) {
  uint8_t length[FIXED_LIT_CODES];
  uint16_t lenSym[FIXED_LIT_CODES], distSym[MAX_DIST_CODES];
  Huffman lenCode, distCode;
  lenCode.symbol = lenSym;
  distCode.symbol = distSym;
  int sym = 0;
  for (; sym < 144; sym++) length[sym] = 8;
  for (; sym < 256; sym++) length[sym] = 9;
  for (; sym < 280; sym++) length[sym] = 7;
  for (; sym < FIXED_LIT_CODES; sym++) length[sym] = 8;
  construct(lenCode, length, FIXED_LIT_CODES);
  for (sym = 0; sym < MAX_DIST_CODES; sym++) length[sym] = 5;
  construct(distCode, length, MAX_DIST_CODES);
  codes(s, lenCode, distCode);
}

void dynamicBlock(State &s) {
  static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  uint8_t length[MAX_LIT_CODES + MAX_DIST_CODES];
  uint16_t lenSym[MAX_LIT_CODES], distSym[MAX_DIST_CODES];
  Huffman lenCode, distCode;
  lenCode.symbol = lenSym;
  distCode.symbol = distSym;

  const int nlen = (int)bits(s, 5) + 257;
  const int ndist = (int)bits(s, 5) + 1;
  const int ncode = (int)bits(s, 4) + 4;
  if (s.failed || nlen > MAX_LIT_CODES || ndist > MAX_DIST_CODES) {
    s.failed = true;
    return;
  }
  // The code of the code lengths
  int index = 0;
  for (; index < ncode; index++) length[ORDER[index]] = (uint8_t)bits(s, 3);
  for (; index < 19; index++) length[ORDER[index]] = 0;
  if (s.failed || construct(lenCode, length, 19) != 0) {
    s.failed = true;
    return;
  }
  // The lengths of the literal / length and the distance codes
  index = 0;
  while (index < nlen + ndist) {
    int symbol = decode(s, lenCode);
    if (s.failed) return;
    if (symbol < 16) {
      length[index++] = (uint8_t)symbol;
      continue;
    }
    int value = 0, repeat;
    if (symbol == 16) {
      if (index == 0) {
        s.failed = true;
        return;
      }
      value = length[index - 1];
      repeat = 3 + (int)bits(s, 2);
    } else if (symbol == 17) {
      repeat = 3 + (int)bits(s, 3);
    } else {
      repeat = 11 + (int)bits(s, 7);
    }
    if (s.failed || index + repeat > nlen + ndist) {
      s.failed = true;
      return;
    }
    while (repeat--) length[index++] = (uint8_t)value;
  }
  if (length[256] == 0) {  // no end code
    s.failed = true;
    return;
  }
  // An incomplete code is allowed only when it has a single code
  int err = construct(lenCode, length, nlen);
  if (err < 0 || (err > 0 && nlen - lenCode.count[0] != 1)) {
    s.failed = true;
    return;
  }
  err = construct(distCode, length + nlen, ndist);
  if (err < 0 || (err > 0 && ndist - distCode.count[0] != 1)) {
    s.failed = true;
    return;
  }
  codes(s, lenCode, distCode);
}

}  // namespace

size_t inflate(const uint8_t *src, size_t srcBytes, void *dst, size_t dstCapacity) {
  if (!src || !dst) return 0;
  State s = {src, srcBytes, 0, (uint8_t *)dst, dstCapacity, 0, 0, 0, false};
  for (;;) {
    const bool last = bits(s, 1) != 0;
    const uint32_t type = bits(s, 2);
    if (s.failed) return 0;
    if (type == 0) {
      storedBlock(s);
    } else if (type == 1) {
      fixedBlock(s);
    } else if (type == 2) {
      dynamicBlock(s);
    } else {
      return 0;
    }
    if (s.failed) return 0;
    if (last) break;
  }
  return s.outPos;
}

bool decompress(const CompressedTexture &src, void *pixels, size_t pixelCapacity, Texture &out) {
  const size_t need = src.pixelBytes();
  if (!src.data || !pixels || need == 0 || pixelCapacity < need) return false;
  if (inflate(src.data, src.dataBytes, pixels, need) != need) return false;
  out = {src.format, src.width, src.height, src.stride, pixels};
  return true;
}

}  // namespace shapoco::gfx2d
