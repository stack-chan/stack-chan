#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace stackchan::expression {
namespace {
constexpr int left = 160, right = 320, height = 240, rowHeight = 44;
int maxScroll(unsigned n) { return std::max(0, int(n) * rowHeight - height); }

uint32_t nextCodepoint(std::string_view &text) {
    unsigned first = uint8_t(text.front());
    text.remove_prefix(1);
    if (first < 128)
        return first;
    unsigned count = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    if (first < 0xc2 || first > 0xf4 || text.size() < count)
        return 0;
    uint32_t value = first & ((1u << (6 - count)) - 1);
    for (unsigned i = 0; i < count; ++i) {
        uint8_t b = text.front();
        text.remove_prefix(1);
        if ((b & 0xc0) != 0x80)
            return 0;
        value = (value << 6) | (b & 0x3f);
    }
    if ((count == 2 && value < 0x800) || (count == 3 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
        return 0;
    return value;
}

template <size_t N> bool validString(const char (&bytes)[N], bool allowEmpty = false) {
    auto end = std::find(bytes, bytes + N, '\0');
    if (end == bytes + N || (!allowEmpty && end == bytes))
        return false;
    std::string_view s(bytes, end - bytes);
    while (!s.empty())
        if (auto c = nextCodepoint(s); c < 32 || c == 127)
            return false;
    return true;
}
bool valid(const sc_drawer_button &b) {
    return b.action_id && b.action_id <= 65535 && validString(b.key) && validString(b.label) &&
           validString(b.icon, true);
}
void rect(Surface s, int x, int y, int w, int h, uint16_t color) {
    int x0 = std::max(x, s.originX), x1 = std::min(x + w, s.originX + s.width);
    if (x0 >= x1)
        return;
    for (int i = std::max(s.originY, y); i < std::min(y + h, s.originY + s.height); ++i) {
        auto line = s.pixels + (i - s.originY) * s.stride;
        std::fill(line + (x0 - s.originX), line + (x1 - s.originX), color);
    }
}

extern "C" const uint8_t _binary_drawer_font_bin_start[];

constexpr int glyphRecord = 31;
unsigned word(const uint8_t *p) { return p[0] | unsigned(p[1]) << 8; }
const uint8_t *findGlyph(uint32_t cp) {
    const uint8_t *drawerFont = _binary_drawer_font_bin_start + 2;
    int lo = 0, hi = word(_binary_drawer_font_bin_start);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const auto *glyph = drawerFont + mid * glyphRecord;
        if (word(glyph) == cp)
            return glyph;
        if (word(glyph) < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return nullptr;
}
void label(Surface s, int x, int y, std::string_view text) {
    int y0 = std::max(0, s.originY - y), y1 = std::min(14, s.originY + s.height - y);
    if (y0 >= y1)
        return;
    while (!text.empty()) {
        auto glyph = findGlyph(nextCodepoint(text));
        if (!glyph)
            glyph = findGlyph('?');
        if (!glyph)
            return;
        int advance = glyph[2];
        if (x + advance > right - 12)
            break;
        for (int row = y0; row < y1; ++row) {
            uint16_t bits = word(glyph + 3 + row * 2);
            for (int i = std::max(0, s.originX - x); i < std::min(advance, s.originX + s.width - x); ++i)
                if (bits & (1u << i))
                    s.pixels[(y + row - s.originY) * s.stride + x + i - s.originX] = 0xffff;
        }
        x += advance;
    }
}
} // namespace

bool DrawerModel::setDrawerButtons(const void *data, size_t size) {
    if (size % sizeof(sc_drawer_button) || size / sizeof(sc_drawer_button) > state_.buttons.size() ||
        (!data && size))
        return false;
    auto *bytes = static_cast<const uint8_t *>(data);
    unsigned count = size / sizeof(sc_drawer_button);
    // Validate the entire borrowed buffer before replacing the visible list.
    for (unsigned i = 0; i < count; ++i) {
        sc_drawer_button next;
        std::memcpy(&next, bytes + i * sizeof(next), sizeof(next));
        if (!valid(next))
            return false;
        for (unsigned j = 0; j < i; ++j) {
            sc_drawer_button prev;
            std::memcpy(&prev, bytes + j * sizeof(prev), sizeof(prev));
            if (!std::strcmp(prev.key, next.key))
                return false;
        }
    }
    std::lock_guard guard(lock_);
    if (size)
        std::memcpy(state_.buttons.data(), data, size);
    state_.count = count;
    state_.scroll = 0;
    state_.pressed = -1;
    return true;
}
bool DrawerModel::addDrawerButton(const void *data, size_t size) {
    if (!data || size != sizeof(sc_drawer_button))
        return false;
    sc_drawer_button b;
    std::memcpy(&b, data, size);
    if (!valid(b))
        return false;
    std::lock_guard guard(lock_);
    for (unsigned i = 0; i < state_.count; ++i)
        if (!std::strcmp(state_.buttons[i].key, b.key)) {
            state_.buttons[i] = b;
            state_.pressed = -1;
            return true;
        }
    if (state_.count == state_.buttons.size())
        return false;
    state_.buttons[state_.count++] = b;
    return true;
}
bool DrawerModel::removeDrawerButton(std::string_view key) {
    std::lock_guard guard(lock_);
    if (key.empty() || key.size() >= sizeof(sc_drawer_button::key))
        return false;
    for (unsigned i = 0; i < state_.count; ++i)
        if (state_.buttons[i].key == key) {
            std::move(state_.buttons.begin() + i + 1, state_.buttons.begin() + state_.count,
                      state_.buttons.begin() + i);
            --state_.count;
            state_.scroll = std::min(state_.scroll, maxScroll(state_.count));
            state_.pressed = -1;
            break;
        }
    return true;
}
void DrawerModel::openDrawer() {
    std::lock_guard guard(lock_);
    state_.opened = true;
}
void DrawerModel::closeDrawer() {
    std::lock_guard guard(lock_);
    state_.opened = false;
    state_.pressed = -1;
}
void DrawerModel::reset() {
    std::lock_guard guard(lock_);
    state_.count = 0;
    state_.opened = false;
    state_.pressed = -1;
    state_.scroll = 0;
}
DrawerSnapshot DrawerModel::snapshot() const {
    std::lock_guard guard(lock_);
    return state_;
}
void DrawerModel::touchBegin(int x, int y) {
    std::lock_guard guard(lock_);
    captured_ = state_.opened;
    dragged_ = false;
    downX_ = x;
    downY_ = y;
    scrollStart_ = state_.scroll;
    int row = (y + state_.scroll) / rowHeight;
    state_.pressed =
        captured_ && x >= left && x < right && y >= 0 && y < height && row < int(state_.count) ? row : -1;
}
void DrawerModel::moved(int x, int y) {
    if (!captured_ || !state_.opened)
        return;
    if (std::abs(y - downY_) > 6 || std::abs(x - downX_) > 6) {
        dragged_ = true;
        state_.pressed = -1;
    }
    if (downX_ >= left && std::abs(y - downY_) >= 8)
        state_.scroll = std::clamp(scrollStart_ + downY_ - y, 0, maxScroll(state_.count));
}
void DrawerModel::touchMove(int x, int y) {
    std::lock_guard guard(lock_);
    moved(x, y);
}
DrawerHit DrawerModel::touchEnd(int x, int y) {
    std::lock_guard guard(lock_);
    moved(x, y);
    DrawerHit hit{captured_, 0};
    if (captured_ && !dragged_ && state_.opened) {
        if (downX_ < left && x < left)
            state_.opened = false;
        else if (state_.pressed >= 0 && x >= left && x < right && y >= 0 && y < height &&
                 state_.pressed == (y + state_.scroll) / rowHeight)
            hit.actionId = uint16_t(state_.buttons[state_.pressed].action_id);
    }
    state_.pressed = -1;
    captured_ = false;
    return hit;
}
void drawDrawer(Surface s, const DrawerSnapshot &state) {
    if (!state.opened)
        return;
    constexpr uint16_t background = 0x2125, pressed = 0x31a7, border = 0x4a8b;
    rect(s, left, 0, right - left, height, background);
    for (unsigned i = 0; i < state.count; ++i) {
        int y = int(i) * rowHeight - state.scroll;
        if (y + rowHeight <= s.originY || y >= s.originY + s.height)
            continue;
        if (int(i) == state.pressed)
            rect(s, left, y, right - left, rowHeight, pressed);
        rect(s, left, y + rowHeight - 1, right - left, 1, border);
        const auto &b = state.buttons[i];
        if (b.icon[0])
            drawDrawerIcon(s, b.icon, {left + 4, int16_t(y + 6)});
        label(s, left + (b.icon[0] ? 36 : 12), y + 15, b.label);
    }
}
} // namespace stackchan::expression
