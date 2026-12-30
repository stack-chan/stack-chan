#pragma once
#include "stackchan/drawer_model.hpp"
#include <cstring>
#include <memory>
#include <new>
#include <string_view>

namespace stackchan::qr {
// Byte mode with ECI 26 (UTF-8), level L. These versions have equal-length
// blocks and fit a 128px sprite atlas at 4, 3 and 2 pixels per module.
struct Version {
    int side, blocks, dataPerBlock, parity, scale;
};
inline constexpr Version small{29, 1, 55, 15, 4};
inline constexpr Version medium{41, 2, 68, 18, 3};
inline constexpr Version large{61, 4, 81, 20, 2};

struct Field {
    uint8_t power[510], log[256];
    Field() {
        int value = 1;
        for (int i = 0; i < 255; ++i) {
            power[i] = power[i + 255] = uint8_t(value);
            log[value] = uint8_t(i);
            value = (value << 1) ^ (value & 128 ? 0x11d : 0);
        }
    }
    uint8_t multiply(uint8_t a, uint8_t b) const {
        return a && b ? power[log[a] + log[b]] : 0;
    }
};
inline void interleave(std::string_view text, Version v, uint8_t* result) {
    uint8_t data[324] = {0x71, 0xa4}; // ECI 26 followed by byte mode
    int pos = 2;
    if (v.side == large.side) data[pos++] = uint8_t(text.size() >> 8);
    data[pos++] = uint8_t(text.size());
    std::memcpy(data + pos, text.data(), text.size());
    pos += text.size();
    const int total = v.blocks * v.dataPerBlock;
    if (pos < total) data[pos++] = 0;
    for (int pad = 0; pos < total; ++pad) data[pos++] = pad % 2 ? 0x11 : 0xec;

    // Reed-Solomon generator in descending powers, leading coefficient 1.
    uint8_t polynomial[21] = {1};
    Field field;
    for (int i = 1; i <= v.parity; ++i) {
        for (int j = i; j > 0; --j) polynomial[j] ^= field.multiply(polynomial[j - 1], field.power[i - 1]);
    }
    for (int block = 0; block < v.blocks; ++block) {
        uint8_t remainder[21]{};
        for (int i = 0; i < v.dataPerBlock; ++i) {
            uint8_t value = data[block * v.dataPerBlock + i];
            result[i * v.blocks + block] = value;
            uint8_t factor = value ^ remainder[0];
            for (int j = 0; j < v.parity; ++j)
                remainder[j] = remainder[j + 1] ^ field.multiply(factor, polynomial[j + 1]);
        }
        for (int j = 0; j < v.parity; ++j)
            result[total + j * v.blocks + block] = remainder[j];
    }
}

struct Matrix {
    uint64_t black[61]{}, reserved[61]{};
    void mark(int x, int y, bool dark) {
        const uint64_t bit = uint64_t(1) << x;
        reserved[y] |= bit;
        if (dark) black[y] |= bit;
        else black[y] &= ~bit;
    }
    void pattern(int cx, int cy, int side, int radius) {
        for (int y = -radius; y <= radius; ++y) {
            for (int x = -radius; x <= radius; ++x) {
                if (cx + x < 0 || cy + y < 0 || cx + x >= side || cy + y >= side) continue;
                int dx = x < 0 ? -x : x, dy = y < 0 ? -y : y;
                int ring = dx > dy ? dx : dy;
                mark(cx + x, cy + y, radius == 2 ? ring != 1 : ring <= 1 || ring == 3);
            }
        }
    }
    void encode(std::string_view text, Version v) {
        const int n = v.side;
        for (int i = 0; i < n; ++i) {
            mark(6, i, !(i & 1));
            mark(i, 6, !(i & 1));
        }
        pattern(3, 3, n, 4);
        pattern(n - 4, 3, n, 4);
        pattern(3, n - 4, n, 4);
        pattern(n - 7, n - 7, n, 2);
        if (n == large.side) {
            pattern(30, 30, n, 2);
            pattern(6, 30, n, 2);
            pattern(30, 6, n, 2);
            pattern(54, 30, n, 2);
            pattern(30, 54, n, 2);
            constexpr unsigned version11 = 0x0bbf6;
            for (int i = 0; i < 18; ++i) {
                bool dark = (version11 >> i) & 1;
                mark(n - 11 + i % 3, i / 3, dark);
                mark(i / 3, n - 11 + i % 3, dark);
            }
        }
        constexpr unsigned format = 0x77c4; // level L, checkerboard mask 0
        for (int i = 0; i < 15; ++i) {
            bool dark = (format >> i) & 1;
            if (i < 8) mark(8, i < 6 ? i : i + 1, dark);
            else mark(i == 8 ? 7 : 14 - i, 8, dark);
            if (i < 8) mark(n - 1 - i, 8, dark);
            else mark(8, n - 15 + i, dark);
        }
        mark(8, n - 8, true);

        uint8_t codewords[405]{};
        interleave(text, v, codewords);
        int bit = 0;
        bool up = true;
        for (int right = n - 1; right > 0; right -= 2) {
            if (right == 6) --right;
            for (int row = 0; row < n; ++row) {
                int y = up ? n - row - 1 : row;
                for (int x = right; x >= right - 1; --x) {
                    if (reserved[y] & (uint64_t(1) << x)) continue;
                    bool dark = (codewords[bit / 8] >> (7 - bit % 8)) & 1;
                    mark(x, y, dark != ((x + y) % 2 == 0));
                    ++bit;
                }
            }
            up = !up;
        }
    }
};

inline sc_status upload(expression::DrawerModel& drawer, const uint8_t* data, uint32_t size) {
    uint32_t session{};
    if (size <= sizeof(session) || size > sizeof(session) + SC_QR_MAX_BYTES)
        return SC_INVALID;
    std::memcpy(&session, data, sizeof(session));
    if (!session || session != drawer.currentMain())
        return SC_INVALID;
    const std::string_view text{reinterpret_cast<const char*>(data + sizeof(session)), size - sizeof(session)};
    const Version v = text.size() <= 52 ? small : text.size() <= 133 ? medium : large;
    struct Tile {
        sc_mini_sprite header;
        uint16_t pixels[64 * 64];
    };
    auto tile = std::unique_ptr<Tile>(new (std::nothrow) Tile);
    if (!tile)
        return SC_LIMIT;
    Matrix matrix{};
    matrix.encode(text, v);
    const int inset = (128 - v.side * v.scale) / 2;
    for (uint8_t slot = 0; slot < 4; ++slot) {
        tile->header = {1, slot, 0, 64, 64, 0x1234};
        for (int y = 0; y < 64; ++y) {
            const int py = y + (slot / 2) * 64 - inset;
            for (int x = 0; x < 64; ++x) {
                const int px = x + (slot % 2) * 64 - inset;
                const bool dark = px >= 0 && py >= 0 && px < v.side * v.scale && py < v.side * v.scale &&
                                  ((matrix.black[py / v.scale] >> (px / v.scale)) & 1);
                tile->pixels[y * 64 + x] = dark ? 0 : 0xffff;
            }
        }
        if (!drawer.setMainCanvas(session, true, tile.get(), sizeof(Tile)))
            return SC_LIMIT;
    }
    return SC_OK;
}
}
