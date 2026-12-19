#pragma once
#include "../components/expression/drawer_glyph.hpp"
#include "stackchan/expression.hpp"
#include <algorithm>
#include <shapoco/gfx2d/graphics2d.hpp>

namespace stackchan::widgets {
enum class Font { widget, settings, brand };
namespace bitmap {
extern "C" const uint8_t _binary_settings_font_bin_start[];

struct Glyph {
    const uint8_t* rows;
    int width, height, advance, dx, dy;
    bool k8;

    bool ink(int x, int y) const {
        return k8 ? rows[y] & (0x80u >> x) : expression::font::word(rows + 2 * y) & (1u << x);
    }
};

inline Glyph lookup(Font font, uint32_t code) {
    using namespace expression::font;
    const auto* base = k8x12(code);
    if (!base && font == Font::settings) {
        if (auto* g = expression::font::lookup(_binary_settings_font_bin_start, 39, code))
            return {g + 7, g[5], g[6], g[2], int8_t(g[3]), 14 - g[6] - int8_t(g[4]), false};
    }
    if (!base) {
        if (auto* g = noto(code))
            return {g + 3, g[2], 14, g[2], 0, 0, false};
        base = k8x12('?');
    }
    return {base + 3, base[2], 12, base[2], 0, font == Font::brand ? 0 : 1, true};
}

inline uint32_t next(std::string_view& input) {
    const auto first = uint8_t(input.front());
    input.remove_prefix(1);
    if (first < 128)
        return first;
    int count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
    if (first < 0xc2 || first > 0xf4)
        return '?';
    uint32_t code = first & (0x3fu >> count);
    while (count--) {
        if (input.empty() || (input.front() & 0xc0) != 0x80)
            return '?';
        code = (code << 6) | (input.front() & 63);
        input.remove_prefix(1);
    }
    return code;
}
} // namespace bitmap

inline void drawText(expression::Surface s, int x, int y, int w, int h, std::string_view value, uint16_t color,
                     Font font = Font::widget, bool left = false, int lineHeight = 0, bool wrap = false) {
    namespace gfx = shapoco::gfx2d;
    if (value.empty() || w <= 0 || h <= 0 || y + h <= s.originY || y >= s.originY + s.height ||
        x + w <= s.originX || x >= s.originX + s.width)
        return;
    const int scale = font == Font::brand ? 2 : 1;
    const int height = font == Font::brand ? 24 : 14;
    if (!lineHeight)
        lineHeight = height;
    int top = y, bottom = y + h;
    if (!wrap) {
        const int block = height + int(std::count(value.begin(), value.end(), '\n')) * lineHeight;
        y += (h - block) / 2;
        // Settings glyphs can extend beyond the baseline into the next row.
        top = std::max(top, y);
        bottom = std::min(bottom, y + block);
    }
    gfx::Graphics2D target(gfx::makeSurface(gfx::PixelFormat::RGB565, s.width, s.height, s.pixels,
                                           s.stride * sizeof(uint16_t)));
    target.setClipRect(x - s.originX, top - s.originY, w, bottom - top);
    const auto ink = gfx::rgb565ToColor(color);
    while (!value.empty() && y < bottom && y < s.originY + s.height) {
        auto line = value;
        int width = 0, breakWidth = 0;
        std::string_view afterBreak;
        while (!value.empty() && value.front() != '\n') {
            auto rest = value;
            const auto code = bitmap::next(rest);
            const auto glyph = bitmap::lookup(font, code);
            if (wrap && width && width + glyph.advance * scale > w) {
                if (breakWidth && code < 128) {
                    width = breakWidth;
                    value = afterBreak;
                }
                break;
            }
            width += glyph.advance * scale;
            value = rest;
            if (code >= 128 || code == ' ' || code == '-') {
                breakWidth = width;
                afterBreak = rest;
            }
        }
        line = line.substr(0, line.size() - value.size());
        if (!value.empty() && value.front() == '\n')
            value.remove_prefix(1);
        int pen = x + (left ? 0 : (w - width) / 2);
        while (!line.empty() && pen < x + w && y + height >= s.originY) {
            const auto g = bitmap::lookup(font, bitmap::next(line));
            for (int row = 0; row < g.height; ++row) {
                const int rowY = y + (row + g.dy) * scale - s.originY;
                if (rowY >= s.height || rowY + scale <= 0)
                    continue;
                for (int col = 0; col < g.width;) {
                    if (!g.ink(col, row)) {
                        ++col;
                        continue;
                    }
                    int start = col++;
                    while (col < g.width && g.ink(col, row))
                        ++col;
                    target.fillRect(pen + (start + g.dx) * scale - s.originX, rowY, (col - start) * scale,
                                    scale, ink);
                }
            }
            pen += g.advance * scale;
        }
        y += lineHeight;
    }
}
} // namespace stackchan::widgets
