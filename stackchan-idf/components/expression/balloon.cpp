#include "stackchan/balloon_model.hpp"
#include <algorithm>
#include <cstring>
#include <string_view>

namespace stackchan::expression {
namespace {
extern "C" const uint8_t _binary_balloon_bin_start[];
constexpr int screenW = 320, screenH = 240, padX = 18, padY = 10, lineH = 12;
constexpr size_t textureBytes = 408 * 53 / 2, glyphBytes = 15;
unsigned word(const uint8_t* p) { return unsigned(p[0]) | unsigned(p[1]) << 8; }
const uint8_t* lookup(uint32_t cp) {
    const auto* font = _binary_balloon_bin_start + textureBytes;
    unsigned lo = 0, hi = word(font);
    while (lo < hi) {
        const auto mid = (lo + hi) / 2;
        const auto* glyph = font + 2 + mid * glyphBytes;
        if (word(glyph) == cp) return glyph;
        if (word(glyph) < cp) lo = mid + 1;
        else hi = mid;
    }
    return nullptr;
}
const uint8_t* glyphFor(uint32_t cp) {
    const auto* glyph = lookup(cp);
    return glyph ? glyph : lookup('?');
}
uint32_t decode(std::string_view text, size_t& i) {
    const uint8_t first = text[i++];
    if (first < 0x80) return first;
    const int count = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    if (first < 0xc2 || first > 0xf4 || i + count > text.size()) return 0;
    uint32_t cp = first & (0x7f >> (count + 1));
    for (int n = 0; n < count; ++n) {
        const uint8_t next = text[i++];
        if ((next & 0xc0) != 0x80) return 0;
        cp = (cp << 6) | (next & 63);
    }
    if ((count == 2 && cp < 0x800) || (count == 3 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) return 0;
    return cp;
}
bool validText(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const uint32_t cp = decode(text, i);
        if ((cp < 32 && cp != '\n') || cp == 127) return false;
    }
    return true;
}
template<class Add> int visitLines(const sc_balloon_header& packet, std::string_view text, int width, Add add) {
    size_t start = 0;
    if (packet.rows) {
        for (int row = 0; row < packet.rows; ++row) {
            const auto end = start + packet.row_bytes[row];
            add(row, start, end);
            start = end;
        }
        return packet.rows;
    }
    int row = 0, advance = 0;
    for (size_t i = 0; i < text.size();) {
        const size_t pos = i;
        const auto cp = decode(text, i);
        if (cp == '\n') {
            add(row++, start, pos);
            start = i;
            advance = 0;
            continue;
        }
        const auto* glyph = glyphFor(cp);
        const int w = glyph ? glyph[2] : 4;
        if (pos != start && advance + w > width) {
            add(row++, start, pos);
            start = pos;
            advance = 0;
        }
        advance += w;
    }
    add(row, start, text.size());
    return row + 1;
}
int fallback(int value, int def) { return value == SC_BALLOON_AUTO ? def : value; }

// Piu leaves the cap widths intact and tiles the skin's interior.
int slice(int pos, int size, int first, int last, int source) {
    if (pos < first) return pos;
    if (pos >= size - last) return source - size + pos;
    return first + (pos - first) % (source - first - last);
}
uint16_t blend(uint16_t bg, uint16_t fg, unsigned a) {
    if (a == 15) return fg;
    if (!a) return bg;
    auto mix = [&](unsigned x, unsigned y) { return (x * (15 - a) + y * a + 7) / 15; };
    return uint16_t((mix(bg >> 11, fg >> 11) << 11) |
                    (mix((bg >> 5) & 63, (fg >> 5) & 63) << 5) | mix(bg & 31, fg & 31));
}
}

bool BalloonModel::show(const void* data, size_t size) {
    if (!data || size < sizeof(sc_balloon_header) || size - sizeof(sc_balloon_header) > SC_BALLOON_MAX_TEXT)
        return false;
    sc_balloon_header packet;
    std::memcpy(&packet, data, sizeof(packet));
    const auto& o = packet.options;
    if (o.reserved || o.tail > SC_BALLOON_BOTTOM_RIGHT || packet.rows > SC_BALLOON_MAX_ROWS ||
        fallback(o.width, 0) < 0 || fallback(o.height, 0) < 0) return false;
    const std::string_view text(static_cast<const char*>(data) + sizeof(packet), size - sizeof(packet));
    if (packet.rows) {
        size_t pos = 0;
        for (unsigned i = 0; i < packet.rows; ++i) {
            const size_t n = packet.row_bytes[i];
            if (n > text.size() - pos || !validText(text.substr(pos, n))) return false;
            pos += n;
        }
        if (pos != text.size()) return false;
    } else if (!validText(text)) return false;
    const int left = fallback(o.left, 16), right = fallback(o.right, 16);
    const int width = std::max(0, fallback(o.width, screenW - left - right));
    const int available = std::max(1, width - padX * 2);
    const int lines = visitLines(packet, text, available, [](int, size_t, size_t) {});
    const int height = fallback(o.height, std::max(44, padY * 2 + lines * lineH));
    const int top = fallback(o.top, screenH - fallback(o.bottom, 12) - height);
    std::lock_guard guard(mutex_);
    current_.x = (o.width != SC_BALLOON_AUTO && o.left == SC_BALLOON_AUTO && o.right != SC_BALLOON_AUTO)
                   ? screenW - right - width : left;
    current_.y = top;
    current_.width = width;
    current_.height = height;
    current_.tail = o.tail ? static_cast<sc_balloon_tail>(o.tail) :
                                (o.top != SC_BALLOON_AUTO ? SC_BALLOON_BOTTOM_LEFT : SC_BALLOON_TOP_LEFT);
    std::memcpy(current_.text.data(), text.data(), text.size());
    current_.lineCount = 0;
    visitLines(packet, text, available, [&](int row, size_t begin, size_t end) {
        int y = top + padY + row * lineH;
        if (y < screenH && y + lineH > 0 && y < top + height - padY)
            current_.lines[current_.lineCount++] = {uint16_t(begin), uint16_t(end), int16_t(y)};
    });
    ++revision_;
    return true;
}

void BalloonModel::hide() {
    std::lock_guard guard(mutex_);
    if (current_.width) {
        current_.width = 0;
        ++revision_;
    }
}
void BalloonModel::snapshot(uint64_t& revision, BalloonLayout& destination) const {
    std::lock_guard guard(mutex_);
    if (revision == revision_) return;
    destination = current_;
    revision = revision_;
}

void drawBalloon(Surface s, const BalloonLayout& b, Palette colors) {
    if (!b.width || !b.height) return;
    const int x0 = std::max(b.x, s.originX), x1 = std::min(b.x + b.width, s.originX + s.width);
    const int y0 = std::max(b.y, s.originY), y1 = std::min(b.y + b.height, s.originY + s.height);
    if (x0 >= x1 || y0 >= y1) return;
    const bool up = b.tail == SC_BALLOON_TOP_LEFT || b.tail == SC_BALLOON_TOP_RIGHT;
    const bool right = b.tail == SC_BALLOON_BOTTOM_RIGHT || b.tail == SC_BALLOON_TOP_RIGHT;
    for (int y = y0; y < y1; ++y) {
        int sy = up ? 25 + slice(y - b.y, b.height, 15, 12, 28) : slice(y - b.y, b.height, 12, 12, 25);
        auto* dst = s.pixels + (y - s.originY) * s.stride;
        for (int x = x0; x < x1; ++x) {
            int sx = (right ? 204 : 0) + slice(x - b.x, b.width, 24, 24, 204);
            const uint8_t pair = _binary_balloon_bin_start[(408 * sy + sx) / 2];
            auto& pixel = dst[x - s.originX];
            pixel = blend(pixel, colors.primary, (sx & 1) ? pair & 15 : pair >> 4);
        }
    }
    const int textEnd = b.x + b.width - padX;
    const uint16_t ink = colors.primary == colors.secondary ? 0 : colors.secondary;
    for (unsigned r = 0; r < b.lineCount; ++r) {
        const auto line = b.lines[r];
        if (line.y >= y1 || line.y + lineH <= y0) continue;
        std::string_view text(b.text.data(), line.end);
        int x = b.x + padX;
        for (size_t i = line.begin; i < text.size() && x < textEnd && x < x1;) {
            const auto cp = decode(text, i);
            if (cp == '\n') break;
            const auto* glyph = glyphFor(cp);
            if (!glyph) continue;
            const int end = std::min({x + glyph[2], x1, textEnd});
            for (int y = std::max(y0, int(line.y)); y < std::min({y1, line.y + lineH, b.y+b.height-padY}); ++y) {
                const uint8_t bits = glyph[3 + y - line.y];
                for (int col = std::max(x0, x); col < end; ++col)
                    if (bits & (0x80 >> (col-x)))
                        s.pixels[(y-s.originY)*s.stride+col-s.originX] = ink;
            }
            x += glyph[2];
        }
    }
}
}
