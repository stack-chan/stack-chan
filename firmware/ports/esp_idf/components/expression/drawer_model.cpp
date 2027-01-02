#include "ui_spans.hpp"
#ifdef STACKCHAN_SHAPOGFX_UI
#include <shapoco/gfx2d/graphics2d.hpp>
#endif
#include "avatar3d/gestures.hpp"
#include "drawer_glyph.hpp"
#include "stackchan/chat_audioio_abi.h"
#include "stackchan/drawer_model.hpp"
#include "../../../../runtime/scene3d_retained.hpp"
#include "stackchan/scene3d_validation.hpp"
#include "stackchan/round_rect.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace stackchan::expression {
extern "C" const uint8_t _binary_task_indicator_bin_start[];
namespace {
constexpr int right = 320, height = 240, rowHeight = 44;
constexpr int avatarPageAfterModSlots = std::tuple_size_v<decltype(DrawerSnapshot::items)>;
struct AvatarChoice {
    int scene;
    std::string_view label;
};
constexpr AvatarChoice avatarChoices[]{
    {-1, "Classic face"},   {ui::Reset, "Auto play"}, {ui::None, "3D face"},    {ui::Demo, "Hands demo"},
    {ui::Clap, "Clap"},     {ui::Think, "Think"},     {ui::Janken, "Janken"},   {ui::Free, "Free hands"},
    {ui::Frown, "Frown"},   {ui::Angry, "Angry"},     {ui::Worried, "Worried"}, {ui::Cry, "Cry"},
    {ui::Love, "Love"},     {ui::Sleep, "Sleep"},     {ui::Mic, "Mic"},         {ui::Book, "Book"},
    {ui::Guitar, "Guitar"}, {ui::Mug, "Mug"},         {ui::Bongo, "Bongo"},     {ui::DJ, "DJ"},
    {ui::Keys, "Keys"},     {ui::Lever, "Levers"},    {ui::Wheel, "Wheel"},     {ui::Camera, "Camera"},
    {ui::Whisk, "Whisk"},   {ui::Paint, "Paint"},     {ui::Water, "Water"},     {ui::Loupe, "Loupe"},
};
int maxDrawerScroll(const DrawerSnapshot& state) {
    int bottom = 0;
    for (unsigned row = 0; row < drawerRowCount(state); ++row)
        bottom += drawerRowHeight(state, row);
    return std::max(0, bottom - height);
}
int drawerRowAt(const DrawerSnapshot& state, int y) {
    int offset = y + state.scroll;
    if (y < 0 || y >= height)
        return -1;
    if (state.drawerPage >= 0 && y < drawerRowHeight(state, 0))
        return 0;
    for (unsigned row = 0; row < drawerRowCount(state); ++row) {
        offset -= drawerRowHeight(state, row);
        if (offset < 0)
            return int(row);
    }
    return -1;
}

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

template <size_t N> bool validString(const char (&bytes)[N], bool allowEmpty = false, bool multiline = false) {
    auto end = std::find(bytes, bytes + N, '\0');
    if (end == bytes + N || (!allowEmpty && end == bytes))
        return false;
    std::string_view s(bytes, end - bytes);
    while (!s.empty())
        if (auto c = nextCodepoint(s); (c < 32 && !(multiline && c == '\n')) || c == 127)
            return false;
    return true;
}
bool valid(const sc_drawer_button &b) {
    return b.action_id && b.action_id <= 65535 && validString(b.key) && validString(b.label) &&
           validString(b.icon, true);
}
bool validAppId(std::string_view id) {
    bool separator = true;
    for (char c : id) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) separator = false;
        else {
            if (separator || (c != '.' && c != '_' && c != '-')) return false;
            separator = true;
        }
    }
    return !separator;
}
bool normalizeTitle(char (&bytes)[129]) {
    std::string_view input(bytes);
    auto text = input;
    size_t first = input.size(), end = 0;
    unsigned length = 0, endLength = 0;
    while (!text.empty()) {
        auto start = input.size()-text.size();
        uint32_t c = nextCodepoint(text);
        bool space = c == 32 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) ||
                     c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000 || c == 0xfeff;
        if (!space) first = std::min(first,start);
        if (first < input.size()) length += c > 0xffff ? 2 : 1;
        if (!space) { end = input.size()-text.size(); endLength = length; }
    }
    if (end <= first || endLength > 32) return false;
    std::memmove(bytes,bytes+first,end-first);
    bytes[end-first] = 0;
    return true;
}
void rect(Surface s, int x, int y, int w, int h, uint16_t color) {
#ifdef STACKCHAN_SHAPOGFX_UI
    namespace gfx = shapoco::gfx2d;
    gfx::Graphics2D target(
        gfx::makeSurface(gfx::PixelFormat::RGB565, s.width, s.height, s.pixels, s.stride * sizeof(uint16_t)));
    target.fillRect(x - s.originX, y - s.originY, w, h, gfx::rgb565ToColor(color));
#else
    int x0 = std::max(x, s.originX), x1 = std::min(x + w, s.originX + s.width);
    if (x0 >= x1)
        return;
    for (int i = std::max(s.originY, y); i < std::min(y + h, s.originY + s.height); ++i) {
        auto line = s.pixels + (i - s.originY) * s.stride;
        std::fill(line + (x0 - s.originX), line + (x1 - s.originX), color);
    }
#endif
}

void label(Surface s, int x, int y, std::string_view text, uint16_t ink = 0xffff,
           int textRight = right - 12) {
    UiSpans spans(s);
    int y0 = std::max(0, s.originY - y), y1 = std::min(14, s.originY + s.height - y);
    if (y0 >= y1)
        return;
    while (!text.empty()) {
        auto glyph = font::drawerGlyph(nextCodepoint(text));
        int advance = glyph.width();
        if (x + advance > textRight)
            break;
        for (int row = y0; row < std::min(y1, int(glyph.height)); ++row) {
            spans.glyph(std::max(x, s.originX), std::min(x + advance, s.originX + s.width), y + row, ink,
                        [&](int col) { return glyph.ink(col - x, row); });
        }
        x += advance;
    }
}

void contentText(Surface s, std::string_view text) {
    int y = 60;
    while (!text.empty() && y < height) {
        const auto line = text;
        size_t bytes = 0;
        int width = 0;
        while (!text.empty() && text.front() != '\n') {
            auto next = text;
            int advance = font::drawerGlyph(nextCodepoint(next)).width();
            if (width + advance > right - 24) break;
            width += advance;
            bytes += text.size() - next.size();
            text = next;
        }
        label(s, 12, y, line.substr(0,bytes));
        if (!text.empty() && text.front() == '\n') text.remove_prefix(1);
        y += 18;
    }
}

void drawChatIndicator(Surface surface, const DrawerSnapshot& state) {
    if (state.chatState != SC_CHAT_UI_CONNECTING || !state.appBarVisible)
        return;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            unsigned a = _binary_task_indicator_bin_start[y * 64 + state.chatSpinner * 16 + x] >> 4;
            if (!a)
                continue;
            unsigned blend = (a << 1) | (a >> 3);
            auto mix = [blend](unsigned bg, unsigned fg) {
                return (bg * (31 - blend) + fg * blend + 15) / 31;
            };
            rect(surface, 60 + x, 14 + y, 1, 1,
                 uint16_t((mix(4, 31) << 11) | (mix(9, 63) << 5) | mix(5, 31)));
        }
}
void drawChatMeter(Surface surface, const DrawerSnapshot& state) {
    if (state.chatState != SC_CHAT_UI_SPEAKING || state.appBarVisible)
        return;
    constexpr uint16_t mic[]{0x0000, 0x03c0, 0x07e0, 0x07e0, 0x07e0, 0x07e0, 0x17e8, 0x17e8,
                             0x17e8, 0x17e8, 0x13c8, 0x0810, 0x07e0, 0x0180, 0x07e0, 0x0000};
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            if (mic[y] & (1u << x))
                rect(surface, 8 + x, 14 + y, 1, 1, 0xffff);
    rect(surface, 28, 14, 4, 16, 0x2965);
    rect(surface, 28, 30 - state.chatMeter, 4, state.chatMeter, 0x4d6a);
}
void drawFaceBar(Surface s, const DrawerSnapshot& state) {
    if (s.originY >= 44 || s.originY + s.height <= 0) return;
    rect(s, 0, 0, 320, 44, 0x2125);
    if (state.pressedBarButton != FaceBarButton::none) {
        const int left = state.pressedBarButton == FaceBarButton::menu ? 276 : 232;
        const int x = std::max(left, s.originX), end = std::min(left + 44, s.originX + s.width);
        if (end > x) {
            for (int y = std::max(0, s.originY); y < std::min(44, s.originY + s.height); ++y) {
                auto* row = s.pixels + (y - s.originY) * s.stride + x - s.originX;
                graphics::paintRoundRectSpan(row, x - left, y, 44, 44, end - x, 0x31a7);
            }
        }
    }
    if (state.batteryPercent >= 0) {
        rect(s,8,10,40,4,0xffff);
        rect(s,8,30,40,4,0xffff);
        rect(s,8,14,4,16,0xffff);
        rect(s,44,14,4,16,0xffff);
        rect(s,48,18,6,8,0xffff);
        for (int i=0; i<(state.batteryPercent+24)/25; ++i)
            rect(s,14+i*8,16,6,12,0xffff);
    }
    char clock[6] = "--:--";
    if (state.hour >= 0 && state.minute >= 0) {
        clock[0] = char('0'+state.hour/10); clock[1] = char('0'+state.hour%10);
        clock[3] = char('0'+state.minute/10); clock[4] = char('0'+state.minute%10);
    }
    int width = 0;
    for (const char c : std::string_view(clock)) {
        width += font::drawerGlyph(c).width();
    }
    int x = right / 2 - width;
    for (const char c : std::string_view(clock)) {
        const auto glyph = font::drawerGlyph(c);
        for (unsigned y = 0; y < glyph.height; ++y)
            for (unsigned col = 0; col < glyph.width(); ++col)
                if (glyph.ink(col, y))
                    rect(s, x + int(col * 2), 10 + int(y * 2), 2, 2, 0xffff);
        x += int(glyph.width() * 2);
    }
    drawChatIndicator(s, state);
    if (state.appCount)
        drawDrawerIcon(s, "apps", {238, 6});
    drawDrawerIcon(s, "menu", {282, 6});
}

void drawScreen(Surface s, const DrawerSnapshot& state) {
    if (state.screen == ScreenKind::main) {
        if (state.canvas.visible()) state.canvas.draw(s);
        else { rect(s,0,44,right,height-44,0x1082); contentText(s,state.view.text); }
        if (state.appBarVisible)
            drawFaceBar(s, state);
        return;
    }
    if (state.screen == ScreenKind::face) {
        drawChatMeter(s, state);
        if (state.appBarVisible)
            drawFaceBar(s, state);
        return;
    }
    constexpr uint16_t background = 0x1082, surface = 0x2125, pressed = 0x31a7, border = 0x4a8b;
    if (state.screen != ScreenKind::app || !state.canvas.visible())
        rect(s,0,44,right,height-44,background);
    rect(s,0,0,right,44,surface);
    drawDrawerIcon(s,"back",{6,6});
    if (state.screen == ScreenKind::app) {
        for (unsigned i=0;i<state.appCount;++i)
            if (state.apps[i].handle == state.activeHandle) label(s,48,15,state.apps[i].title);
        if (state.canvas.visible()) state.canvas.draw(s);
        else contentText(s,state.view.text);
        return;
    }
    label(s,48,15,hostMessage(state.locale,"miniApps.title"));
    if (!state.appCount) {
        label(s, 12, 136, hostMessage(Locale::ja, "miniApps.empty"), 0xbe19);
        return;
    }
    const int top = std::max(52,s.originY), bottom = std::min(height-8,s.originY+s.height);
    if (top >= bottom) return;
    s.pixels += (top-s.originY)*s.stride;
    s.originY = top;
    s.height = bottom-top;
    for (unsigned i=0;i<state.appCount;++i) {
        int y = 52 + int(i)*rowHeight - state.listScroll;
        if (y+rowHeight <= top || y >= bottom) continue;
        rect(s,0,y,right,rowHeight,int(i)==state.listPressed ? pressed : surface);
        rect(s, 0, y + rowHeight - 1, right, 1, int(i) == state.listPressed ? border : pressed);
        drawDrawerIcon(s, miniAppIcon(state.apps[i].icon), {8, int16_t(y + 6)});
        label(s, 42, y + 16, state.apps[i].title, 0xffff, 312);
    }
}
} // namespace

unsigned drawerRowCount(const DrawerSnapshot& state) {
    if (state.drawerPage == avatarPageAfterModSlots)
        return 1 + std::size(avatarChoices);
    return state.drawerPage < 0 ? state.count + state.avatarEnabled
                                : 1u + state.items[state.drawerPage].spec->count;
}
int drawerRowHeight(const DrawerSnapshot& state, unsigned row) {
    if (state.drawerPage < 0 && row < state.count) {
        const auto& spec = state.items[row].spec;
        if (spec && spec->kind != SC_DRAWER_TOGGLE)
            return 52;
    }
    return rowHeight;
}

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
    state_.items = {};
    state_.drawerPage = -1;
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
    const auto row = drawerSlot(b.key);
    if (row == state_.buttons.size())
        return false;
    state_.items[row] = {};
    replaceDrawerButton(row, b);
    return true;
}
unsigned DrawerModel::drawerSlot(const char* key) const {
    unsigned row = 0;
    while (row < state_.count && std::strcmp(state_.buttons[row].key, key))
        ++row;
    return row;
}
void DrawerModel::replaceDrawerButton(unsigned row, const sc_drawer_button& button) {
    if (state_.drawerPage == int(row)) {
        state_.drawerPage = -1;
        state_.scroll = drawerRootScroll_;
    }
    state_.buttons[row] = button;
    if (row == state_.count)
        ++state_.count;
    state_.scroll = std::min(state_.scroll, maxDrawerScroll(state_));
    state_.pressed = -1;
}
int32_t DrawerModel::addDrawerItem(const void* data, size_t size) {
    sc_drawer_item item{};
    if (!data || size < sizeof(item))
        return SC_INVALID;
    std::memcpy(&item, data, sizeof(item));
    if (!valid(item.button) || item.kind < SC_DRAWER_TOGGLE || item.kind > SC_DRAWER_SWATCH ||
        item.active > 1 || !validString(item.value, true) ||
        (item.kind == SC_DRAWER_TOGGLE && (item.count || item.value[0])) ||
        item.count > SC_DRAWER_OPTION_LIMIT || size != sizeof(item) + item.count * sizeof(sc_drawer_option))
        return SC_INVALID;
    std::unique_ptr<DrawerOptions> spec(new (std::nothrow) DrawerOptions);
    if (!spec)
        return SC_LIMIT;
    int selected = -1;
    if (item.count) {
        spec->options.reset(new (std::nothrow) sc_drawer_option[item.count]);
        if (!spec->options)
            return SC_LIMIT;
        std::memcpy(spec->options.get(), static_cast<const uint8_t*>(data) + sizeof(item),
                    size - sizeof(item));
        for (unsigned i = 0; i < item.count; ++i) {
            const auto& option = spec->options[i];
            if (!validString(option.value) || !validString(option.label) || option.has_color > 1)
                return SC_INVALID;
            for (unsigned j = 0; j < i; ++j)
                if (!std::strcmp(option.value, spec->options[j].value))
                    return SC_INVALID;
            if (!std::strcmp(item.value, option.value))
                selected = int(i);
        }
    }
    std::lock_guard guard(lock_);
    const auto row = drawerSlot(item.button.key);
    if (row == state_.buttons.size() || SC_DRAWER_TOKEN_LIMIT + 1u - nextDrawerToken_ < item.count)
        return SC_LIMIT;
    spec->count = item.count;
    spec->kind = item.kind;
    spec->token = nextDrawerToken_;
    auto& stored = state_.items[row];
    stored.spec.adopt(std::move(spec));
    stored.active = item.active != 0;
    stored.selected = selected;
    replaceDrawerButton(row, item.button);
    nextDrawerToken_ += item.count;
    return SC_OK;
}
bool DrawerModel::setDrawerButtonState(const sc_drawer_toggle& update) {
    if (update.active > 1 || !validString(update.key))
        return false;
    std::lock_guard guard(lock_);
    for (unsigned i = 0; i < state_.count; ++i) {
        auto& item = state_.items[i];
        if (item.spec && item.spec->kind == SC_DRAWER_TOGGLE &&
            !std::strcmp(state_.buttons[i].key, update.key)) {
            item.active = update.active != 0;
            return true;
        }
    }
    return false;
}
bool DrawerModel::readDrawerSelection(sc_drawer_selection& result) const {
    std::lock_guard guard(lock_);
    for (unsigned i = 0; i < state_.count; ++i) {
        const auto& spec = state_.items[i].spec;
        if (spec && result.token >= spec->token && result.token - spec->token < spec->count) {
            result.action_id = uint16_t(state_.buttons[i].action_id);
            std::memcpy(result.value, spec->options[result.token - spec->token].value, sizeof(result.value));
            return true;
        }
    }
    return false;
}
bool DrawerModel::removeDrawerButton(std::string_view key) {
    std::lock_guard guard(lock_);
    if (key.empty() || key.size() >= sizeof(sc_drawer_button::key))
        return false;
    for (unsigned i = 0; i < state_.count; ++i)
        if (state_.buttons[i].key == key) {
            std::move(state_.buttons.begin() + i + 1, state_.buttons.begin() + state_.count,
                      state_.buttons.begin() + i);
            if (state_.drawerPage == int(i)) {
                state_.drawerPage = -1;
                state_.scroll = drawerRootScroll_;
            } else if (state_.drawerPage != avatarPageAfterModSlots && state_.drawerPage > int(i))
                --state_.drawerPage;
            std::move(state_.items.begin() + i + 1, state_.items.begin() + state_.count,
                      state_.items.begin() + i);
            state_.items[--state_.count] = {};
            state_.scroll = std::min(state_.scroll, maxDrawerScroll(state_));
            state_.pressed = -1;
            break;
        }
    return true;
}
void DrawerModel::reveal() {
    if (!state_.appBarVisible && state_.chatState == SC_CHAT_UI_CONNECTING) {
        chatConnectAt_ = now_;
        state_.chatSpinner = 0;
    }
    if (state_.fullScreen)
        return;
    state_.appBarVisible = true;
    hideAt_ = now_ + 4000;
}
void DrawerModel::returnToFace() {
    timelines.invalidateScreen(state_.mainSession);
    state_.mainSession = 0;
    faceInput_ = {};
    if (!++state_.faceVisibilityEpoch) ++state_.faceVisibilityEpoch;
    state_.retainedMain = false;
    state_.retainedMainToken=state_.retainedMainSession=0;
    state_.fullScreen = false;
    state_.widgetRevision = 0;
    password_.reset();
    widgets_.reset();
    thumbnail_.reset();
    state_.screen = ScreenKind::face;
    if (state_.opened)
        moveDrawer(false);
    state_.activeHandle = 0;
    state_.view = {};
    state_.canvas = {};
    state_.listPressed = -1;
    reveal();
}
void DrawerModel::tick(uint64_t ms) {
    std::lock_guard guard(lock_);
    now_ = ms;
    if (state_.chatState == SC_CHAT_UI_CONNECTING)
        state_.chatSpinner = uint8_t(((ms - chatConnectAt_) / 250) % 4);
    if (drawerTimeline_) {
        sc_timeline_sample sample{};
        if (timelines.read(animation::Owner::host, drawerTimeline_, 0, sample)) {
            state_.drawerEdge = sample.value;
        } else {
            drawerTimeline_ = 0;
            state_.drawerEdge = state_.opened ? drawerOpenX : drawerHiddenX;
        }
    }
    if (!clockStarted_) {
        clockStarted_ = true;
        reveal();
    } else if (state_.screen == ScreenKind::face && !touching_ && ms >= hideAt_) {
        state_.appBarVisible = false;
    }
}
int DrawerModel::batteryPercent() const {
    std::lock_guard guard(lock_);
    return state_.batteryPercent;
}
void DrawerModel::setChatStatus(uint32_t state, uint32_t level) {
    std::lock_guard guard(lock_);
    if (state == SC_CHAT_UI_CONNECTING && state_.chatState != SC_CHAT_UI_CONNECTING) {
        if (state_.screen == ScreenKind::face)
            reveal();
        chatConnectAt_ = now_;
        state_.chatSpinner = 0;
    }
    state_.chatState = uint8_t(state);
    state_.chatMeter = uint8_t((std::min<uint32_t>(level, 2000) * 16 + 1000) / 2000);
}
void DrawerModel::setStatus(int hour, int minute, int batteryPercent) {
    std::lock_guard guard(lock_);
    state_.hour = hour >= 0 && hour < 24 ? hour : -1;
    state_.minute = minute >= 0 && minute < 60 ? minute : -1;
    state_.batteryPercent = batteryPercent >= 0 && batteryPercent <= 100 ? batteryPercent : -1;
}
void DrawerModel::moveDrawer(bool open) {
    const auto owner = animation::Owner::host;
    sc_timeline_sample current{};
    const bool live = drawerTimeline_ && timelines.read(owner, drawerTimeline_, 0, current);
    if (state_.opened == open && (!live || !current.running))
        return;
    if (live)
        state_.drawerEdge = current.value;
    state_.opened = open;
    state_.drawerFrom = state_.drawerEdge;
    state_.drawerStartedMs = now_;
    const int target = open ? drawerOpenX : drawerHiddenX;
    if (!live)
        drawerTimeline_ = timelines.create(owner, state_.drawerEdge);
    if (!drawerTimeline_ || !timelines.to(owner, drawerTimeline_, target, 180, SC_TIMELINE_QUAD_OUT))
        state_.drawerEdge = target;
}
void DrawerModel::enableAvatar3d() {
    std::lock_guard guard(lock_);
    if (!state_.avatarEnabled) {
        state_.avatarEnabled = true;
        state_.avatarScene = ui::None;
        ++state_.avatarRevision;
    }
}
void DrawerModel::openDrawer() {
    std::lock_guard guard(lock_);
    moveDrawer(true);
}
void DrawerModel::closeDrawer() {
    std::lock_guard guard(lock_);
    moveDrawer(false);
    state_.pressed = -1;
    reveal();
}
bool DrawerModel::registerMiniApp(const void *data, size_t size) {
    sc_mini_app app{};
    if (!data || size != sizeof(app)) return false;
    std::memcpy(&app, data, size);
    if (!app.handle || app.handle > 65535 || app.icon >= SC_MINI_ICON_COUNT || app.reserved ||
        !validString(app.id) || !validAppId(app.id) || !validString(app.title) || !normalizeTitle(app.title))
        return false;
    std::lock_guard guard(lock_);
    if (state_.appCount == state_.apps.size()) return false;
    for (unsigned i = 0; i < state_.appCount; ++i) {
        if (state_.apps[i].handle == app.handle || std::strcmp(state_.apps[i].id,app.id) == 0)
            return false;
    }
    auto end = state_.apps.begin()+state_.appCount;
    auto insert = std::upper_bound(state_.apps.begin(),end,app,[](const auto &a,const auto &b) {
        return std::strcmp(a.title,b.title)<0;
    });
    std::move_backward(insert,end,end+1);
    *insert = app;
    ++state_.appCount;
    ++state_.appRevision;
    return true;
}
bool DrawerModel::unregisterMiniApp(std::string_view id) {
    std::lock_guard guard(lock_);
    for (unsigned i = 0; i < state_.appCount; ++i) {
        if (id != state_.apps[i].id) continue;
        if (state_.apps[i].handle == state_.activeHandle) returnToFace();
        std::move(state_.apps.begin()+i+1, state_.apps.begin()+state_.appCount, state_.apps.begin()+i);
        --state_.appCount;
        ++state_.appRevision;
        if (!state_.appCount && state_.screen == ScreenKind::launcher) returnToFace();
        state_.listPressed = -1;
        state_.listScroll = std::min(state_.listScroll,std::max(0,int(state_.appCount)*rowHeight-180));
        return true;
    }
    return false;
}
bool DrawerModel::setMiniAppView(const void *data, size_t size) {
    sc_mini_app_view view{};
    if (!data || size != sizeof(view)) return false;
    std::memcpy(&view,data,size);
    if (!validString(view.text,true,true) || view.reserved[0] || view.reserved[1] || view.reserved[2]) return false;
    std::lock_guard guard(lock_);
    if (state_.screen != ScreenKind::app || view.handle != state_.activeHandle) return false;
    state_.canvas = {};
    state_.view = view;
    return true;
}
bool DrawerModel::setMiniAppCanvas(const void *data,size_t size) {
    std::lock_guard guard(lock_);
    return state_.screen == ScreenKind::app && state_.canvas.present(data,size,state_.activeHandle);
}
bool DrawerModel::setMiniAppSprite(const void *data,size_t size) {
    std::lock_guard guard(lock_);
    return state_.screen == ScreenKind::app && state_.canvas.uploadSprite(data,size,state_.activeHandle);
}
bool DrawerModel::beginCanvasCallback(uint16_t handle, CanvasCallback &callback) const {
    std::lock_guard guard(lock_);
    if (!handle || state_.activeHandle != handle) return false;
    callback = {state_.canvas, canvasSession_, handle};
    return true;
}
bool DrawerModel::isCurrent(const CanvasCallback &callback) const {
    std::lock_guard guard(lock_);
    return state_.activeHandle == callback.handle && canvasSession_ == callback.session;
}
bool DrawerModel::updateCallbackCanvas(CanvasCallback &callback, bool sprite, const void *data, size_t size) {
    std::lock_guard guard(lock_);
    const bool accepted = sprite ? callback.canvas.uploadSprite(data, size, callback.handle)
                                 : callback.canvas.present(data, size, callback.handle);
    if (accepted && state_.activeHandle == callback.handle && canvasSession_ == callback.session)
        state_.canvas = callback.canvas;
    return accepted;
}
bool DrawerModel::setMain(sc_mini_app_view& view) {
    return setMain(view, 0);
}
bool DrawerModel::setMain(sc_mini_app_view& view, uint16_t app) {
    if (!validString(view.text,true,true)) return false;
    std::lock_guard guard(lock_);
    if (!nextMain_) return false;
    if (app && (state_.screen != ScreenKind::app || state_.activeHandle != app))
        return false;
    returnToFace();
    state_.screen = app ? ScreenKind::app : ScreenKind::main;
    state_.activeHandle = app;
    state_.mainSession = nextMain_++;
    view.handle = state_.mainSession;
    state_.view = view;
    return true;
}
uint32_t DrawerModel::currentMain() const {
    std::lock_guard guard(lock_);
    return state_.mainSession;
}
void DrawerModel::closeMain(uint32_t session) {
    std::lock_guard guard(lock_);
    if (session && session==state_.mainSession) returnToFace();
}
uint32_t DrawerModel::widgetRevision(uint32_t session) const {
    std::lock_guard guard(lock_);
    return session == state_.mainSession ? state_.widgetRevision : 0;
}
bool DrawerModel::disableButton(uint32_t session, uint16_t id) {
    std::lock_guard guard(lock_);
    if (!widgets_ || session != state_.mainSession || !id || id > widgets_->count ||
        !sc_widget_is_button(widgets_->nodes[id - 1].kind))
        return false;
    widgets_->disabledButtons |= uint16_t(1u << (id - 1));
    ++state_.widgetRevision;
    return true;
}
uint32_t DrawerModel::createModTimeline(int32_t initial, uint32_t scope) {
    std::lock_guard guard(lock_);
    if (scope && scope != state_.mainSession)
        return 0;
    return timelines.create(animation::Owner::mod, initial, scope);
}
bool DrawerModel::bindAnimation(const sc_timeline_binding& target) {
    std::lock_guard guard(lock_);
    return widgets_ && state_.mainSession == target.session && target.node &&
           target.node <= widgets_->count && timelines.bind(animation::Owner::mod, target);
}
void DrawerModel::applyAnimation(const sc_timeline_binding& target, int32_t value) {
    std::lock_guard guard(lock_);
    if (!widgets_ || state_.mainSession != target.session || !target.node || target.node > widgets_->count ||
        !timelines.bound(target, value))
        return;
    auto& rect = widgets_->nodes[target.node - 1].bounds;
    auto& coordinate = target.axis == SC_TIMELINE_X ? rect.x : rect.y;
    auto next = int16_t(std::clamp<int32_t>(value, -32768, 32767));
    if (coordinate != next) {
        coordinate = next;
        ++state_.widgetRevision;
    }
}
int32_t DrawerModel::createWidget(sc_widget& n) {
    std::lock_guard guard(lock_);
    const bool background = n.kind == SC_WIDGET_SCREEN_BACKGROUND;
    if (background && state_.activeHandle)
        return SC_INVALID;
    const bool icon = n.kind == SC_WIDGET_ICON;
    const bool image = n.kind == SC_WIDGET_IMAGE64;
    if (image && (n.bounds.width != thumbnail::width || n.bounds.height != thumbnail::width))
        return SC_INVALID;
    const bool stencil = n.kind == SC_WIDGET_STENCIL;
    const bool styled = n.kind == SC_WIDGET_STYLED_BUTTON || n.kind == SC_WIDGET_STYLED_BOX;
    if (styled) {
        sc_widget_box_caption box;
        static_assert(sizeof(box) == sizeof(n.text));
        std::memcpy(&box, n.text, sizeof(box));
        if (!validString(box.caption, true) || box.style.left_aligned > 1 ||
            box.style.border_width * 2 > std::min(n.bounds.width, n.bounds.height) ||
            box.style.inset >= n.bounds.width)
            return SC_INVALID;
    }
    const bool seek = n.kind == SC_WIDGET_SEEK || n.kind == SC_WIDGET_SEEK_DISABLED;
    if (seek && (n.color > 100 || n.bounds.width <= 16 || n.bounds.height < 22))
        return SC_INVALID;
    if (stencil) {
        for (unsigned offset = 0; offset < sizeof(n.text); offset += sizeof(sc_widget_span)) {
            sc_widget_span span;
            std::memcpy(&span, n.text + offset, sizeof(span));
            if (!span.width)
                break;
            if (!span.height || span.x + span.width > n.bounds.width ||
                span.y + span.height > n.bounds.height || offset == sizeof(n.text) - sizeof(span))
                return SC_INVALID;
        }
    }
    const bool label = sc_widget_is_label(n.kind);
    const bool levelRow = n.kind == SC_WIDGET_LEVEL_ROW;
    if (levelRow && (n.color > 4 || n.bounds.width < 54 || n.bounds.height < 30))
        return SC_INVALID;
    if (background &&
        (widgets_ || n.parent || n.bounds.x || n.bounds.y || n.bounds.width != 320 || n.bounds.height != 240))
        return SC_INVALID;
    if (!n.session || n.session != state_.mainSession || n.id || n.kind < SC_WIDGET_CONTAINER ||
        (n.kind > SC_WIDGET_PASSWORD && !sc_widget_is_button(n.kind) && !background && !label && !icon &&
         !image && !stencil && !seek && !styled) ||
        (n.kind == SC_WIDGET_SLIDER && (n.color > 100 || n.bounds.width <= 24)) || n.bounds.width <= 0 ||
        n.bounds.height <= 0 || n.bounds.width > 320 ||
        n.bounds.height > (background || state_.fullScreen ? 240 : 196) ||
        (!stencil && !styled && !validString(n.text, true, true)))
        return SC_INVALID;
    const bool namedIcon =
        icon || (n.kind >= SC_WIDGET_ACTION_BUTTON && n.kind <= SC_WIDGET_PLAIN_BUTTON && n.text[0]);
    if (namedIcon ? !hasDrawerIcon(n.text) : (!label && !levelRow && !stencil && !styled && n.text[0]))
        return SC_INVALID;
    const unsigned count = widgets_ ? widgets_->count : 0;
    if (n.parent > count || (n.parent && sc_widget_is_label(widgets_->nodes[n.parent - 1].kind)))
        return SC_INVALID;
    if (count == SC_WIDGET_LIMIT)
        return SC_LIMIT;
    if (!widgets_)
        widgets_.reset(new (std::nothrow) WidgetTree);
    if (!widgets_)
        return SC_LIMIT;
    if (n.kind == SC_WIDGET_PASSWORD) {
        if (password_ || n.bounds.width < 160 || n.bounds.height < 90 || n.color > count ||
            (n.color && !sc_widget_is_button(widgets_->nodes[n.color - 1].kind)))
            return SC_INVALID;
        password_.reset(new (std::nothrow) Password);
        if (!password_)
            return SC_LIMIT;
        password_->node = uint16_t(count + 1);
    }
    n.id = uint16_t(++widgets_->count);
    if (background) {
        state_.fullScreen = true;
        state_.appBarVisible = false;
    }
    widgets_->nodes[count] = n;
    ++state_.widgetRevision;
    return SC_OK;
}
bool DrawerModel::setWidgetLabel(const sc_widget& n) {
    std::lock_guard guard(lock_);
    if (!widgets_ || n.session != state_.mainSession || !n.id || n.id > widgets_->count ||
        !validString(n.text, true, true))
        return false;
    auto& label = widgets_->nodes[n.id - 1];
    const bool levelRow = label.kind == SC_WIDGET_LEVEL_ROW;
    if (levelRow ? n.kind != SC_WIDGET_LEVEL_ROW || n.color > 4
                 : !sc_widget_is_label(label.kind) || n.kind == SC_WIDGET_LEVEL_ROW)
        return false;
    if (widgets_->extendedText[n.id - 1] || std::strcmp(label.text, n.text) ||
        (levelRow && (label.color != n.color || label.bounds.y != n.bounds.y))) {
        if (levelRow) {
            label.color = n.color;
            label.bounds.y = n.bounds.y;
        }
        std::memcpy(label.text, n.text, sizeof(n.text));
        widgets_->extendedText[n.id - 1].reset();
        ++state_.widgetRevision;
    }
    return true;
}
bool DrawerModel::setWidgetText(uint32_t session, uint16_t id, std::string text, uint8_t lineHeight) {
    std::lock_guard guard(lock_);
    if (!widgets_ || session != state_.mainSession || !id || id > widgets_->count ||
        !sc_widget_is_label(widgets_->nodes[id - 1].kind))
        return false;
    widgets_->extendedText[id - 1] = std::make_shared<const std::string>(std::move(text));
    widgets_->lineHeights[id - 1] = lineHeight;
    ++state_.widgetRevision;
    return true;
}
bool DrawerModel::copyWidgets(uint32_t session, uint32_t revision, WidgetTree& out, uint16_t* changed) const {
    std::lock_guard guard(lock_);
    if (!widgets_ || session != state_.mainSession || revision != state_.widgetRevision)
        return false;
    if (changed) {
        static_assert(SC_WIDGET_LIMIT <= 16);
        *changed = widgets_->disabledButtons ^ out.disabledButtons;
        for (unsigned i = 0; i < widgets_->count; ++i) {
            if (i >= out.count || std::memcmp(&widgets_->nodes[i], &out.nodes[i], sizeof(sc_widget)) ||
                widgets_->extendedText[i] != out.extendedText[i] ||
                widgets_->lineHeights[i] != out.lineHeights[i] ||
                (widgets_->imageNode == i + 1 && widgets_->imageRevision != out.imageRevision))
                *changed |= 1u << i;
        }
    }
    out = *widgets_;
    return true;
}
bool DrawerModel::setThumbnail(uint32_t session, uint16_t id, const thumbnail::Image& image) {
    std::lock_guard guard(lock_);
    if (!widgets_ || session != state_.mainSession || !id || id > widgets_->count ||
        widgets_->nodes[id - 1].kind != SC_WIDGET_IMAGE64 ||
        (widgets_->imageNode && widgets_->imageNode != id))
        return false;
    if (!thumbnail_)
        thumbnail_.reset(new (std::nothrow) thumbnail::Image);
    if (!thumbnail_)
        return false;
    *thumbnail_ = image;
    widgets_->imageNode = id;
    widgets_->imageRevision = ++state_.widgetRevision;
    return true;
}
bool DrawerModel::copyThumbnail(uint32_t session, uint32_t revision, thumbnail::Image& out) const {
    std::lock_guard guard(lock_);
    if (!thumbnail_ || !widgets_ || session != state_.mainSession || revision != widgets_->imageRevision)
        return false;
    out = *thumbnail_;
    return true;
}
bool DrawerModel::setWidgetSlider(const sc_widget& n) {
    std::lock_guard guard(lock_);
    if (!widgets_ || n.session != state_.mainSession || !n.id || n.id > widgets_->count || n.color > 100)
        return false;
    auto& target = widgets_->nodes[n.id - 1];
    if (!sc_widget_is_slider(target.kind) && target.kind != SC_WIDGET_SEEK_DISABLED)
        return false;
    if (target.color != n.color) {
        target.color = n.color;
        ++state_.widgetRevision;
    }
    return true;
}
bool DrawerModel::setButtonColor(const sc_widget_button_color& change) {
    std::lock_guard guard(lock_);
    if (!widgets_ || !change.session || change.session != state_.mainSession || !change.id ||
        change.id > widgets_->count)
        return false;
    auto& node = widgets_->nodes[change.id - 1];
    if (node.kind != SC_WIDGET_BUTTON && node.kind != SC_WIDGET_ROW_BUTTON &&
        node.kind != SC_WIDGET_ACTION_BUTTON)
        return false;
    if (node.color != change.color) {
        node.color = change.color;
        ++state_.widgetRevision;
    }
    return true;
}
bool DrawerModel::setScrollChildTop(const sc_widget_child_top& change) {
    std::lock_guard guard(lock_);
    if (!widgets_ || !change.session || change.session != state_.mainSession || !change.id ||
        change.id > widgets_->count)
        return false;
    auto& node = widgets_->nodes[change.id - 1];
    if (!node.parent || widgets_->nodes[node.parent - 1].kind != SC_WIDGET_SCROLL_REGION)
        return false;
    if (node.bounds.y != change.top) {
        node.bounds.y = change.top;
        ++state_.widgetRevision;
    }
    return true;
}
bool DrawerModel::trackingMain(uint32_t session) const {
    std::lock_guard guard(lock_);
    return session && state_.mainSession == session && !state_.opened && touching_ &&
           downTarget_ == Target::content;
}
bool DrawerModel::widgetSlider(uint32_t session, uint16_t id) const {
    std::lock_guard guard(lock_);
    return widgets_ && session == state_.mainSession && id && id <= widgets_->count &&
           sc_widget_is_slider(widgets_->nodes[id - 1].kind);
}
bool DrawerModel::updatePassword(uint32_t session, uint16_t id, const char* value) {
    std::lock_guard guard(lock_);
    if (!password_ || state_.mainSession != session || password_->node != id || !value)
        return false;
    auto size = std::strlen(value);
    if (size > 64)
        return false;
    password_->clear();
    std::memcpy(password_->bytes, value, size);
    return true;
}
bool DrawerModel::takePassword(uint32_t session, uint16_t id, char (&out)[65]) {
    std::lock_guard guard(lock_);
    if (!password_ || state_.mainSession != session || password_->node != id)
        return false;
    std::memcpy(out, password_->bytes, sizeof(out));
    password_->clear();
    return true;
}
bool DrawerModel::widgetButton(uint32_t session, uint16_t id) const {
    std::lock_guard guard(lock_);
    return widgets_ && session == state_.mainSession && id && id <= widgets_->count &&
           (widgets_->nodes[id - 1].kind != SC_WIDGET_LEVEL_ROW || widgets_->nodes[id - 1].color) &&
           (sc_widget_is_button(widgets_->nodes[id - 1].kind) ||
            widgets_->nodes[id - 1].kind == SC_WIDGET_PASSWORD);
}
bool DrawerModel::setMainText(const sc_mini_app_view& view) {
    if (!validString(view.text,true,true)) return false;
    std::lock_guard guard(lock_);
    if (!view.handle || view.handle!=state_.mainSession) return false;
    state_.view=view;
    state_.canvas={};
    state_.retainedMain=false;
    return true;
}
bool DrawerModel::setMainCanvas(uint32_t session,bool sprite,const void* data,size_t size) {
    std::lock_guard guard(lock_);
    if (!session || session!=state_.mainSession) return false;
    const auto ok=sprite ? state_.canvas.uploadSprite(data,size,1) : state_.canvas.present(data,size,1);
    if(ok && !sprite)state_.retainedMain=false;
    return ok;
}
int32_t DrawerModel::setMainScene3D(uint32_t session,const void* data,size_t size) {
    std::unique_lock writer(sceneWriter_,std::try_to_lock);
    if(!writer.owns_lock()) return SC_BUSY;
    MiniCanvas next;
    {
        std::lock_guard guard(lock_);
        if(!session || session!=state_.mainSession) return SC_INVALID;
        next=state_.canvas;
    }
    if(!scene3d::validate(data,size,1)) return SC_INVALID;
    const auto now=std::chrono::steady_clock::now();
    if(now<nextScene_) return SC_BUSY;
    nextScene_=now+std::chrono::milliseconds(40);
    const auto status=next.presentScene(data);
    if(status!=SC_OK) return status;
    std::lock_guard guard(lock_);
    if(session!=state_.mainSession) return SC_INVALID;
    state_.canvas=next;
    state_.retainedMain=false;
    return SC_OK;
}
int32_t DrawerModel::retainedCaps(sc_scene3d_caps& cap) const {
#ifndef STACKCHAN_SHAPOGFX_UI
    return SC_UNAVAILABLE;
#else
    if(!scene3d::role(cap.role))return SC_INVALID;
    cap=scene3d::caps(cap.role);return SC_OK;
#endif
}
int32_t DrawerModel::openRetainedRole(sc_scene3d_scope& scope) {
    sc_scene3d_caps cap{};cap.role=scope.role;
    const auto supported=retainedCaps(cap);
    if(supported!=SC_OK)return supported;
    std::lock_guard guard(lock_);
    if(scope.token)return SC_INVALID;
    if(scope.role==SC_SCENE3D_FOREGROUND) {
        if(!scope.main_session || scope.main_session!=state_.mainSession)return SC_INVALID;
        if(state_.retainedMainToken)return SC_BUSY;
        if(!nextMain_)return SC_LIMIT;
        state_.retainedMainSession=scope.main_session;
        scope.token=state_.retainedMainToken=nextMain_++;return SC_OK;
    }
    if(scope.main_session || state_.faceSceneToken)return SC_BUSY;
    if(!nextMain_)return SC_LIMIT;
    state_.faceSceneToken=nextMain_++;state_.faceSceneRecovery=true;
    state_.faceSceneCanvas={};scope.token=state_.faceSceneToken;return SC_OK;
}
bool DrawerModel::ownsRetainedRole(uint32_t role,uint32_t token) const {
    std::lock_guard guard(lock_);
    return token && ((role==SC_SCENE3D_FOREGROUND && state_.retainedMainToken==token && state_.retainedMainSession==state_.mainSession) ||
                     (role==SC_SCENE3D_FACE && state_.faceSceneToken==token));
}
int32_t DrawerModel::closeRetainedRole(const sc_scene3d_scope& scope) {
    std::lock_guard guard(lock_);
    if(!scope.token)return SC_INVALID;
    if(scope.role==SC_SCENE3D_FOREGROUND && scope.token==state_.retainedMainToken && scope.main_session==state_.retainedMainSession && state_.mainSession==scope.main_session){
        if(state_.retainedMain){state_.canvas={};state_.retainedMain=false;}
        state_.retainedMainToken=state_.retainedMainSession=0;return SC_OK;
    }
    if(scope.role==SC_SCENE3D_FACE && !scope.main_session && state_.faceSceneToken==scope.token){
        state_.faceSceneCanvas={};state_.faceSceneToken=0;
        // A failed or closed face provider returns to the ordinary 2D recovery design.
        state_.faceSceneRecovery=true;return SC_OK;
    }
    return SC_INVALID;
}
int32_t DrawerModel::setRetainedScene(const sc_scene3d_v2_frame& frame,const scene3d::RetainedMesh& mesh,const sc_scene3d_pose* pose,const uint8_t* layer,unsigned count,uint32_t sampleEpoch) {
    if (pose && !scene3d::validPose(*pose,mesh.triangleCount,SC_SCENE3D_V2_MAX_TRIANGLES)) return SC_INVALID;
    if(!scene3d::validCamera(frame))return SC_INVALID;
    std::unique_lock writer(sceneWriter_,std::try_to_lock);
    if(!writer.owns_lock())return SC_BUSY;
    const bool face=frame.mesh.role==SC_SCENE3D_FACE;
    auto owns=[&]{
        return frame.mesh.token && (face ? state_.faceSceneToken==frame.mesh.token :
            frame.mesh.role==SC_SCENE3D_FOREGROUND && state_.retainedMainToken==frame.mesh.token && state_.retainedMainSession==state_.mainSession);
    };
    MiniCanvas next;
    uint32_t visibilityEpoch;
    {
        std::lock_guard guard(lock_);
        if(!owns())return SC_INVALID;
        if(face && state_.screen!=ScreenKind::face)return SC_BUSY;
        visibilityEpoch=state_.faceVisibilityEpoch;
        if(face && sampleEpoch && sampleEpoch!=visibilityEpoch) return SC_BUSY;
        next=face?state_.faceSceneCanvas:state_.canvas;
    }
    const auto now=std::chrono::steady_clock::now();
    if(now<nextScene_)return SC_BUSY;
    nextScene_=now+std::chrono::milliseconds(40);
    const auto result=next.presentRetained(frame,mesh,face?0:44,pose,layer,count);
    if(result!=SC_OK)return result;
    std::lock_guard guard(lock_);
    if(!owns())return SC_INVALID;
    if(face && (state_.screen!=ScreenKind::face || visibilityEpoch!=state_.faceVisibilityEpoch))
        return SC_BUSY;
    if(face)state_.faceSceneCanvas=next;
    else {state_.canvas=next;state_.retainedMain=true;}
    return SC_OK;
}
void DrawerModel::openMiniAppLauncher() {
    std::lock_guard guard(lock_);
    if (!state_.appCount) return;
    returnToFace();
    state_.screen = ScreenKind::launcher;
    state_.appBarVisible = true;
    state_.listScroll = 0;
    state_.listPressed = -1;
}
uint16_t DrawerModel::exitMiniApp() {
    std::lock_guard guard(lock_);
    auto handle = state_.activeHandle;
    returnToFace();
    return handle;
}
uint16_t DrawerModel::activeMiniApp() const {
    std::lock_guard guard(lock_);
    return state_.activeHandle;
}
int32_t DrawerModel::addFaceButton(sc_face_button& b) {
    std::lock_guard guard(lock_);
    if (b.token || b.x < 0 || b.y < 0 || b.width < 1 || b.height < 1 || b.x + b.width > right ||
        b.y + b.height > height || b.width * b.height > 12800 || !validString(b.label))
        return SC_INVALID;
    if (state_.faceButton.token)
        return SC_BUSY;
    if (nextFaceButton_ > SC_FACE_BUTTON_TOKEN_LIMIT)
        return SC_LIMIT;
    b.token = nextFaceButton_++;
    state_.faceButton = b;
    return SC_OK;
}
bool DrawerModel::removeFaceButton(uint32_t token) {
    std::lock_guard guard(lock_);
    if (!token || token != state_.faceButton.token)
        return false;
    state_.faceButton = {};
    state_.faceButtonPressed = false;
    return true;
}
void DrawerModel::publishFaceFrame(const sc_face_frame& input,uint32_t visibility) {
    std::lock_guard guard(lock_);
    if (visibility == state_.faceVisibilityEpoch && input.token && input.token == state_.faceSceneToken && state_.screen == ScreenKind::face)
        faceInput_ = input;
}
int32_t DrawerModel::readFaceFrame(sc_face_frame& input,uint32_t* visibility) const {
    std::lock_guard guard(lock_);
    if (!input.token || input.token != state_.faceSceneToken) return SC_INVALID;
    if (state_.screen != ScreenKind::face || faceInput_.token != input.token) return SC_BUSY;
    if (visibility) *visibility=state_.faceVisibilityEpoch;
    input = faceInput_;
    return SC_OK;
}
void DrawerModel::finishFaceRecovery() {
    std::lock_guard guard(lock_);
    if (!state_.faceSceneToken) state_.faceSceneRecovery = false;
}
bool DrawerModel::ownsFaceButton(uint32_t token) const {
    std::lock_guard guard(lock_);
    return token && state_.faceButton.token == token;
}
void DrawerModel::reset() {
    std::lock_guard guard(lock_);
    state_.chatState = state_.chatMeter = state_.chatSpinner = 0;
    state_.count = state_.appCount = 0;
    if (state_.avatarEnabled && state_.avatarScene != ui::None) {
        state_.avatarScene = ui::None;
        ++state_.avatarRevision;
    }
    ++state_.appRevision;
    state_.items = {};
    state_.drawerPage = -1;
    state_.pressed = -1;
    state_.scroll = state_.listScroll = 0;
    touching_ = false;
    state_.faceButton = {};
    if(state_.faceSceneToken){state_.faceSceneToken=0;state_.faceSceneRecovery=true;state_.faceSceneCanvas={};}
    state_.faceButtonPressed = false;
    if (drawerTimeline_)
        timelines.dispose(animation::Owner::host, drawerTimeline_);
    drawerTimeline_ = 0;
    state_.opened = false;
    state_.drawerEdge = state_.drawerFrom = drawerHiddenX;
    clockStarted_ = false;
    returnToFace();
}
bool DrawerSnapshot::sameDrawerContent(const DrawerSnapshot& other) const {
    return drawerPage == other.drawerPage && count == other.count && scroll == other.scroll &&
           pressed == other.pressed && avatarEnabled == other.avatarEnabled &&
           avatarScene == other.avatarScene && items == other.items &&
           std::memcmp(buttons.data(), other.buttons.data(), count * sizeof(sc_drawer_button)) == 0;
}
DrawerUpdate DrawerModel::snapshot(DrawerSnapshot& shown) const {
    std::lock_guard guard(lock_);
    auto update = DrawerUpdate::full;
    if (touching_ && downTarget_ == Target::drawer && downX_ >= drawerOpenX && shown.opened &&
        state_.opened && shown.drawerEdge == drawerOpenX && state_.drawerEdge == drawerOpenX &&
        shown.screen == ScreenKind::face && state_.screen == ScreenKind::face)
        update = shown.sameDrawerContent(state_) ? DrawerUpdate::faceOnly : DrawerUpdate::panelFirst;
    shown = state_;
    return update;
}
DrawerSnapshot DrawerModel::snapshot() const {
    std::lock_guard guard(lock_);
    return state_;
}
DrawerModel::Target DrawerModel::target(int x,int y) const {
    if (state_.opened || x >= state_.drawerEdge)
        return Target::drawer;
    if (state_.appBarVisible && y >= 0 && y < 44 && x >= 0 && x < right) {
        if (state_.screen == ScreenKind::face || state_.screen == ScreenKind::main) {
            if (x >= right-44) return Target::menu;
            if (state_.appCount && x >= right-88) return Target::apps;
        } else if (x < 44) return Target::back;
    }
    const auto& b = state_.faceButton;
    if (state_.screen == ScreenKind::face && b.token && x >= b.x && y >= b.y && x < b.x + b.width &&
        y < b.y + b.height)
        return Target::faceButton;
    switch (state_.screen) {
        case ScreenKind::launcher: return Target::launcher;
        case ScreenKind::main:
        case ScreenKind::app: return Target::content;
        default: return Target::face;
    }
}
int DrawerModel::launcherRow(int x,int y) const {
    if (x < 0 || x >= right || y < 52 || y >= height-8) return -1;
    const int row = (y-52+state_.listScroll)/rowHeight;
    return row < int(state_.appCount) ? row : -1;
}
DrawerHit DrawerModel::touchBegin(int x,int y) {
    std::lock_guard guard(lock_);
    touching_ = true;
    downTarget_ = target(x,y);
    if (downTarget_ == Target::faceButton) {
        downId_ = state_.faceButton.token;
        state_.faceButtonPressed = true;
        return {true, 0, SC_FACE_BUTTON_EVENT + 2 * downId_ + 1, 0};
    }
    state_.pressedBarButton = downTarget_ == Target::apps   ? FaceBarButton::apps
                              : downTarget_ == Target::menu ? FaceBarButton::menu
                                                            : FaceBarButton::none;
    dragged_ = false;
    downX_ = x;
    downY_ = y;
    downId_ = 0;
    if (downTarget_ == Target::back)
        downId_ = state_.activeHandle;
    else if (downTarget_ == Target::content)
        downId_ = state_.mainSession ? state_.mainSession : state_.activeHandle;
    scrollStart_ = downTarget_ == Target::launcher ? state_.listScroll : state_.scroll;
    if (downTarget_ == Target::launcher) {
        state_.listPressed = launcherRow(x,y);
        if (state_.listPressed >= 0) downId_ = state_.apps[state_.listPressed].handle;
    }
    state_.pressed = downTarget_ == Target::drawer && state_.opened && x >= state_.drawerEdge && x < right
                         ? drawerRowAt(state_, y)
                         : -1;
    if (state_.pressed >= 0)
        downId_ = 1;
    DrawerHit hit{downTarget_!=Target::face,0};
    if (downTarget_==Target::content && !state_.mainSession && state_.canvas.visible() && x>=0 && x<right && y>=44 && y<height)
        hit.event = SC_MINI_APP_TOUCH_BEGIN_BASE + (uint32_t(x)<<8) + uint32_t(y-44);
    return hit;
}
void DrawerModel::moved(int x,int y) {
    if (!touching_) return;
    const int tolerance =
        downTarget_ == Target::apps || downTarget_ == Target::menu || downTarget_ == Target::launcher ? 8 : 6;
    if (std::abs(y - downY_) > tolerance || std::abs(x - downX_) > tolerance) {
        dragged_ = true;
        state_.pressedBarButton = FaceBarButton::none;
        state_.pressed = state_.listPressed = -1;
    }
    if (downTarget_ == Target::drawer && state_.opened && downX_ >= state_.drawerEdge && dragged_)
        state_.scroll = std::clamp(scrollStart_ + downY_ - y, 0, maxDrawerScroll(state_));
    if (std::abs(y - downY_) < 8)
        return;
    if (downTarget_ == Target::launcher && downY_ >= 52 && downY_ < height - 8 &&
        std::abs(y - downY_) > tolerance && state_.screen == ScreenKind::launcher)
        state_.listScroll = std::clamp(scrollStart_+downY_-y,0,std::max(0,int(state_.appCount)*rowHeight-180));
}
void DrawerModel::touchMove(int x,int y) {
    std::lock_guard guard(lock_);
    moved(x,y);
}
void DrawerModel::activateDrawerRow(unsigned row, DrawerHit& hit) {
    if (state_.drawerPage == avatarPageAfterModSlots) {
        if (row) {
            state_.avatarScene = avatarChoices[row - 1].scene;
            ++state_.avatarRevision;
            moveDrawer(false);
            reveal();
        }
        state_.drawerPage = -1;
        state_.scroll = std::min(drawerRootScroll_, maxDrawerScroll(state_));
    } else if (state_.drawerPage < 0 && state_.avatarEnabled && row == state_.count) {
        drawerRootScroll_ = state_.scroll;
        state_.drawerPage = avatarPageAfterModSlots;
        state_.scroll = 0;
    } else if (state_.drawerPage >= 0) {
        auto& item = state_.items[state_.drawerPage];
        if (row) {
            item.selected = int(row - 1);
            hit.event = SC_DRAWER_SELECTION_BASE + item.spec->token + row - 1;
        }
        state_.drawerPage = -1;
        state_.scroll = std::min(drawerRootScroll_, maxDrawerScroll(state_));
    } else {
        const auto& item = state_.items[row];
        if (item.spec && item.spec->kind != SC_DRAWER_TOGGLE) {
            drawerRootScroll_ = state_.scroll;
            state_.drawerPage = int(row);
            state_.scroll = 0;
        } else
            hit.actionId = uint16_t(state_.buttons[row].action_id);
    }
}
DrawerHit DrawerModel::touchEnd(int x,int y) {
    std::lock_guard guard(lock_);
    if (!touching_) return {true,0};
    if (downTarget_ == Target::faceButton) {
        touching_ = false;
        state_.faceButtonPressed = false;
        return {true, 0, downId_ == state_.faceButton.token ? SC_FACE_BUTTON_EVENT + 2 * downId_ : 0, 0};
    }
    moved(x,y);
    touching_ = false;
    state_.pressedBarButton = FaceBarButton::none;
    DrawerHit hit{downTarget_ != Target::face,0};
    const bool capturedBarButton =
        (downTarget_ == Target::apps || downTarget_ == Target::menu) && downTarget_ == target(downX_, downY_);
    if (!dragged_ && (capturedBarButton || downTarget_ == target(x, y))) {
        switch (downTarget_) {
        case Target::faceButton:
            break;
        case Target::face: reveal(); break;
        case Target::menu:
            moveDrawer(true);
            break;
        case Target::drawer:
            if (downId_ == 0 && x < state_.drawerEdge) {
                moveDrawer(false);
                reveal();
            } else if (state_.pressed >= 0 && x >= state_.drawerEdge && x < right && y >= 0 && y < height &&
                       state_.pressed == drawerRowAt(state_, y))
                activateDrawerRow(unsigned(state_.pressed), hit);
            break;
        case Target::apps:
            if (state_.mainSession) { hit.event=SC_MAIN_CHANGED; returnToFace(); }
            state_.screen = ScreenKind::launcher;
            state_.listScroll = 0;
            break;
        case Target::launcher: {
            const int row = state_.listPressed;
            if (row >= 0 && row < int(state_.appCount) && downId_ == state_.apps[row].handle) {
                state_.screen = ScreenKind::app;
                state_.activeHandle = uint16_t(downId_);
                ++canvasSession_;
                state_.view = {};
                state_.view.handle = downId_;
                hit.event = SC_MINI_APP_CREATE_BASE + downId_;
            }
            break;
        }
        case Target::back:
            if (downId_ != state_.activeHandle) break;
            if (state_.activeHandle) hit.event = SC_MINI_APP_DISPOSE_BASE + state_.activeHandle;
            returnToFace();
            break;
        case Target::content:
            if (state_.mainSession) {
                const int top = state_.fullScreen ? 0 : 44;
                if (downId_ == state_.mainSession && downY_ >= top && x >= 0 && x < right && y >= top &&
                    y < height) {
                    hit.event = SC_MAIN_TOUCH_BASE + (uint32_t(x) << 8) + uint32_t(y - top);
                    hit.mainSession=state_.mainSession;
                }
                break;
            }
            if (downId_ == state_.activeHandle && downY_ >= 44 && x >= 0 && x < right && y >= 44 && y < height)
                hit.event = SC_MINI_APP_TOUCH_BASE + (uint32_t(x)<<8) + uint32_t(y-44);
            break;
        }
    }
    state_.pressed = state_.listPressed = -1;
    return hit;
}
void drawDrawerBase(Surface s, const DrawerSnapshot& state) {
    drawScreen(s, state);
}
void drawDrawer(Surface s, const DrawerSnapshot& state) {
    drawDrawer(s, state, 0);
}
void drawDrawer(Surface s, const DrawerSnapshot& state, uint16_t) {
    drawScreen(s, state);
    drawDrawerOverlay(s, state);
}
void drawDrawerOverlay(Surface s, const DrawerSnapshot& state, bool showHeading) {
    const int left = state.drawerEdge;
    if (left >= right)
        return;
    constexpr uint16_t background = 0x2125, pressed = 0x31a7, border = 0x4a8b;
    rect(s, left, 0, right - left, height, background);
    auto text = [&](int x, int y, std::string_view value) {
        label(s, left + x, y, value, 0xffff, left + right - drawerOpenX - 12);
    };
    auto valueText = [&](int x, int y, std::string_view value, bool choiceMark) {
        std::array<char, sizeof(sc_drawer_option::label) + 3> bytes{};
        char* out = bytes.data();
        if (choiceMark) {
            *out++ = '>';
            *out++ = ' ';
        }
        out = std::copy(value.begin(), value.end(), out);
        if (!choiceMark)
            out = std::copy_n("  >", 3, out);
        text(x, y, {bytes.data(), size_t(out - bytes.data())});
    };
    const bool submenu = state.drawerPage >= 0;
    const int heading = submenu ? drawerRowHeight(state, 0) : 0;
    int bottom = heading - state.scroll;
    for (unsigned i = submenu ? 1 : 0; i < drawerRowCount(state); ++i) {
        const int y = bottom;
        bottom += drawerRowHeight(state, i);
        if (bottom <= s.originY || y >= s.originY + s.height)
            continue;
        const bool scenes = state.drawerPage == avatarPageAfterModSlots;
        if (scenes || (!submenu && state.avatarEnabled && i == state.count)) {
            bool selected = scenes && avatarChoices[i - 1].scene == state.avatarScene;
            if (selected || int(i) == state.pressed)
                rect(s, left, y, right - left, bottom - y, pressed);
            rect(s, left, bottom - 1, right - left, 1, selected ? border : pressed);
            if (selected)
                valueText(12, y + 16, avatarChoices[i - 1].label, true);
            else
                text(12, y + 16, scenes ? avatarChoices[i - 1].label : "3D Avatar  >");
            continue;
        }
        const auto& item = state.items[submenu ? unsigned(state.drawerPage) : i];
        const bool highlighted = submenu ? int(i - 1) == item.selected : int(i) == state.pressed;
        if (highlighted)
            rect(s, left, y, right - left, bottom - y, pressed);
        rect(s, left, bottom - 1, right - left, 1, highlighted ? border : pressed);
        if (submenu) {
            const auto& option = item.spec->options[i - 1];
            const int x = option.has_color ? 38 : 12;
            if (option.has_color)
                rect(s, left + 12, y + 14, 16, 16, option.color);
            if (highlighted)
                valueText(x, y + 16, option.label, true);
            else
                text(x, y + 16, option.label);
            continue;
        }
        const auto& button = state.buttons[i];
        if (item.spec && (item.spec->kind == SC_DRAWER_CHOICE || item.spec->kind == SC_DRAWER_SWATCH)) {
            text(12, y + 8, button.label);
            const bool swatch = item.spec->kind == SC_DRAWER_SWATCH;
            const auto* option = item.selected >= 0 ? &item.spec->options[item.selected] : nullptr;
            if (swatch && option && option->has_color)
                rect(s, left + 12, y + 27, 16, 16, option->color);
            valueText(swatch ? 36 : 20, y + 30, option ? option->label : "", false);
        } else {
            const bool toggle = item.spec && item.spec->kind == SC_DRAWER_TOGGLE;
            if (toggle)
                rect(s, left + 12, y + 14, 16, 16, item.active ? 0x464f : 0x632d);
            else if (button.icon[0])
                drawDrawerIcon(s, button.icon, {int16_t(left + 4), int16_t(y + 6)});
            text(toggle || button.icon[0] ? 36 : 12, y + 16, button.label);
        }
    }
    if (submenu) {
        rect(s, left, 0, right - left, heading, background);
        rect(s, left, heading - 1, right - left, 1, pressed);
        drawDrawerIcon(s, "back", {int16_t(left + 6), 6});
        if (showHeading)
            text(40, 15,
                 state.drawerPage == avatarPageAfterModSlots ? "3D Avatar"
                                                             : state.buttons[state.drawerPage].label);
    }
}
} // namespace stackchan::expression
