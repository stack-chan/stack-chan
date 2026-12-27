// QR byte mode, low error correction, mask 0. Geometry and Reed-Solomon
// coefficients depend only on the version, so build them outside the event loop.
// Project Nayuki v1.8.0, commit 720f62bddb7226106071d4728c292cb1df519ceb.
// The vendored geometry and polynomial helpers support constant evaluation here.
#pragma once
#include "vendor/platform_qrcodegen.inc"
#include <stdint.h>
#undef strlen
#undef strchr
#undef abs
#undef labs
#undef assert
#undef testable

namespace hub::qr {
struct Plan {
    unsigned size, capacity, blocks, parity;
    const uint16_t* modules;
    const uint8_t* coordinates;
    const uint8_t (*products)[32];
};

template <unsigned Version> struct Layout {
    static constexpr unsigned Capacity = getNumDataCodewords(Version, qrcodegen_Ecc_LOW);
    static constexpr unsigned Blocks = NUM_ERROR_CORRECTION_BLOCKS[qrcodegen_Ecc_LOW][Version];
    static constexpr unsigned Parity = ECC_CODEWORDS_PER_BLOCK[qrcodegen_Ecc_LOW][Version];
    static constexpr int side = Version * 4 + 17;
    static constexpr unsigned raw = Capacity + Blocks * Parity;
    // A cell selects a stream bit. The high bit inverts it. The sentinel
    // at raw*8 selects a permanent zero for fixed patterns and remainder bits.
    uint16_t modules[side * side]{};
    uint8_t products[Parity][32]{};
    uint8_t coordinates[120]{};

    constexpr Layout() {
        uint8_t functions[qrcodegen_BUFFER_LEN_FOR_VERSION(Version)]{};
        uint8_t colors[sizeof(functions)]{};
        initializeFunctionModules(Version, functions);
        initializeFunctionModules(Version, colors);
        drawLightFunctionModules(colors, Version);
        drawFormatBits(qrcodegen_Ecc_LOW, qrcodegen_Mask_0, colors);
        constexpr int scale = 120 / side, offset = (120 - side * scale) / 2;
        for (int i = 0; i < 120; ++i)
            coordinates[i] = i < offset || i >= offset + scale * side ? 255 : (i - offset) / scale;

        // Map the interleaved stream onto contiguous data and parity blocks.
        unsigned word[raw]{}, n = 0;
        constexpr unsigned shortLen = Capacity / Blocks, shortCount = Blocks - Capacity % Blocks;
        for (unsigned offset = 0; offset <= shortLen; ++offset)
            for (unsigned block = 0; block < Blocks; ++block)
                if (offset < shortLen || block >= shortCount)
                    word[n++] = block * shortLen + (block > shortCount ? block - shortCount : 0) + offset;
        for (unsigned offset = 0; offset < Parity; ++offset)
            for (unsigned block = 0; block < Blocks; ++block)
                word[n++] = Capacity + block * Parity + offset;

        unsigned index = 0;
        for (int right = side - 1; right > 0; right -= 2) {
            if (right == 6)
                --right;
            for (int row = 0; row < side; ++row) {
                int y = (right + 1) & 2 ? row : side - 1 - row;
                for (int x = right; x >= right - 1; --x) {
                    auto& cell = modules[y * side + x];
                    if (getModuleBounded(functions, x, y))
                        continue;
                    cell = index < raw * 8 ? word[index / 8] * 8 + 7 - index % 8 : raw * 8;
                    if (!((x + y) & 1))
                        cell |= 0x8000;
                    ++index;
                }
            }
        }
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x)
                if (getModuleBounded(functions, x, y))
                    modules[y * side + x] = raw * 8 | (getModuleBounded(colors, x, y) ? 0x8000 : 0);

        // Field multiplication distributes over XOR, so two nibble tables
        // per coefficient cover all input bytes in 32 entries.
        uint8_t divisor[Parity]{};
        reedSolomonComputeDivisor(Parity, divisor);
        for (unsigned i = 0; i < Parity; ++i)
            for (unsigned j = 0; j < 16; ++j) {
                products[i][j] = reedSolomonMultiply(divisor[i], j);
                products[i][16 + j] = reedSolomonMultiply(divisor[i], j << 4);
            }
    }
    constexpr Plan plan() const { return {side, Capacity, Blocks, Parity, modules, coordinates, products}; }
};
template <unsigned Version> inline constexpr Layout<Version> layout{};
inline constexpr Plan versions[]{
    layout<1>.plan(), layout<2>.plan(), layout<3>.plan(), layout<4>.plan(), layout<5>.plan(),
    layout<6>.plan(), layout<7>.plan(), layout<8>.plan(), layout<9>.plan(), layout<10>.plan(),
};

class Encoder {
    Plan plan_{};
    uint8_t bytes_[Layout<10>::raw + 1]{};
    unsigned position_{}, block_{}, blockEnd_{};

  public:
    void begin(const char* text, unsigned length) {
        for (auto& version : versions) {
            plan_ = version;
            if (length + 2 <= plan_.capacity)
                break;
        }
        const bool small = plan_.size < 57;
        // Mode and count occupy 12 bits through version 9, then 20 bits.
        unsigned n = 0;
        bytes_[n++] = 0x40 | (small ? length >> 4 : length >> 12);
        if (!small)
            bytes_[n++] = length >> 4;
        unsigned carry = length << 4;
        for (unsigned i = 0; i < length; ++i) {
            auto byte = static_cast<uint8_t>(text[i]);
            bytes_[n++] = carry | (byte >> 4);
            carry = byte << 4;
        }
        bytes_[n++] = carry;
        for (unsigned pad = 0xec; n < plan_.capacity; pad ^= 0xfd)
            bytes_[n++] = pad;
        for (unsigned i = n; i <= n + plan_.blocks * plan_.parity; ++i)
            bytes_[i] = 0;
        block_ = position_ = 0;
        blockEnd_ = plan_.capacity / plan_.blocks;
    }
    bool advanceParity() {
        unsigned stop = position_ + 12;
        while (position_ < stop && position_ < plan_.capacity) {
            auto* parity = bytes_ + plan_.capacity + block_ * plan_.parity;
            auto factor = bytes_[position_++] ^ parity[0];
            auto product = [&](unsigned i) {
                return plan_.products[i][factor & 15] ^ plan_.products[i][16 + (factor >> 4)];
            };
            for (unsigned i = 0; i + 1 < plan_.parity; ++i)
                parity[i] = parity[i + 1] ^ product(i);
            parity[plan_.parity - 1] = product(plan_.parity - 1);
            if (position_ == blockEnd_) {
                ++block_;
                unsigned shortBlocks = plan_.blocks - plan_.capacity % plan_.blocks;
                blockEnd_ += plan_.capacity / plan_.blocks + (block_ >= shortBlocks);
            }
        }
        return position_ == plan_.capacity;
    }
    unsigned coordinate(unsigned pixel) const { return plan_.coordinates[pixel]; }
    bool dark(unsigned x, unsigned y) const {
        auto cell = plan_.modules[y * plan_.size + x];
        unsigned bit = cell & 0x7fff;
        return ((bytes_[bit >> 3] >> (bit & 7)) ^ (cell >> 15)) & 1;
    }
};
} // namespace hub::qr
