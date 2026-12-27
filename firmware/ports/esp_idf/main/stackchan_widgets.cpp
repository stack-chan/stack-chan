#include "stackchan_widgets.hpp"
#include "stackchan/round_rect.hpp"
#include "stackchan_password_keys.hpp"
#include "stackchan_widget_font.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

namespace stackchan::widgets {
namespace {
using expression::Surface;
namespace gfx = shapoco::gfx2d;

// Half-open coordinates in the widget viewport. The LCD offset is applied only at flush.
struct Rect {
    int x{}, y{}, w{}, h{};
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    Rect intersect(Rect b) const {
        const int l = std::max(x, b.x), t = std::max(y, b.y);
        return {l, t, std::min(x + w, b.x + b.w) - l, std::min(y + h, b.y + b.h) - t};
    }
    void include(Rect b) {
        if (b.empty())
            return;
        if (empty()) {
            *this = b;
            return;
        }
        const int l = std::min(x, b.x), t = std::min(y, b.y);
        *this = {l, t, std::max(x + w, b.x + b.w) - l, std::max(y + h, b.y + b.h) - t};
    }
};

Surface clipped(Surface s, Rect rect) {
    auto a = rect.intersect({s.originX, s.originY, s.width, s.height});
    if (a.empty())
        return {};
    return {s.pixels + (a.y - s.originY) * s.stride + (a.x - s.originX), a.w, a.h, s.stride, a.x, a.y};
}

void fill(Surface s, Rect r, uint16_t color, uint8_t opacity = 255) {
    gfx::Graphics2D target(
        gfx::makeSurface(gfx::PixelFormat::RGB565, s.width, s.height, s.pixels, s.stride * sizeof(uint16_t)));
    target.setOpacity(opacity);
    target.fillRect(r.x - s.originX, r.y - s.originY, r.w, r.h, gfx::rgb565ToColor(color));
}

int inset(uint16_t kind) {
    return kind == SC_WIDGET_SLIDER ? 12 : 8;
}

void drawSlider(Surface s, Rect r, uint16_t kind, int percent) {
    const bool seek = kind != SC_WIDGET_SLIDER;
    const int margin = inset(kind);
    const int width = r.w - 2 * margin;
    const int y = r.y + (seek ? 13 : (r.h - 4) / 2);
    const int x = r.x + margin;
    const int value = (width * percent + 50) / 100;
    fill(s, {x, y, width, 4}, seek ? 0xcebc : 0x4a8b);
    if (value)
        fill(s, {x, y, value, 4}, seek ? 0x231d : 0x45fd);
    if (seek)
        fill(s, {x + value - 4, y - 5, 8, 14}, kind == SC_WIDGET_SEEK ? 0x231d : 0x9517);
    else
        fill(s, {x + value - 7, y - 9, 14, 22}, 0xffff);
}

void drawBox(Surface s, Rect r, const sc_widget& node, bool pressed) {
    sc_widget_box_caption box;
    std::memcpy(&box, node.text, sizeof(box));
    const auto& style = box.style;
    fill(s, r, pressed ? style.pressed : node.color, style.opacity);
    const int border = style.border_width;
    if (border) {
        fill(s, {r.x, r.y, r.w, border}, style.border);
        fill(s, {r.x, r.y + r.h - border, r.w, border}, style.border);
        fill(s, {r.x, r.y, border, r.h}, style.border);
        fill(s, {r.x + r.w - border, r.y, border, r.h}, style.border);
    }
    const int left = style.left_aligned ? style.inset : border;
    drawText(s, r.x + left, r.y, r.w - left - border, r.h, box.caption, style.foreground, Font::widget,
             style.left_aligned);
}

void drawLevel(Surface s, Rect r, const sc_widget& row) {
    fill(s, r, row.color ? 0x2125 : 0x1082);
    if (row.color) {
        fill(s, {r.x, r.y + r.h - 1, r.w, 1}, 0x31a7);
        for (int i = 0; i < 4; ++i)
            fill(s, {r.x + 10 + 6 * i, r.y + (r.h - 40) / 2 + 24 - 4 * i, 4, 5 + 4 * i},
                 i < row.color ? 0xffff : 0x632d);
    }
    const int left = row.color ? 42 : 12;
    drawText(s, r.x + left, r.y - (row.color ? 10 : 0), r.w - left - 10, r.h, row.text,
             row.color ? 0xffff : 0xbe19, Font::settings, true);
}

void drawButton(Surface s, Rect r, const sc_widget& node, bool pressed, bool enabled) {
    auto color = node.color;
    if (pressed && node.kind == SC_WIDGET_FLAT_BUTTON)
        color = color == 0x231d ? 0x1a7b : 0xcebc;
    if (pressed && (node.kind == SC_WIDGET_ROW_BUTTON || node.kind == SC_WIDGET_ACTION_BUTTON))
        color = 0x31a7;
    if (node.kind == SC_WIDGET_ACTION_BUTTON && r.w >= 12 && r.h >= 12) {
        for (int y = 0; y < s.height; ++y)
            graphics::paintRoundRectSpan(s.pixels + y * s.stride, s.originX - r.x, s.originY + y - r.y, r.w,
                                         r.h, s.width, color);
    } else if (node.kind != SC_WIDGET_PLAIN_BUTTON && node.kind != SC_WIDGET_ICON) {
        fill(s, r, color);
    }
    if (node.kind == SC_WIDGET_ROW_BUTTON)
        fill(s, {r.x, r.y + r.h - 1, r.w, 1}, color == 0x31a7 ? 0x4a8b : 0x31a7);
    if (node.text[0]) {
        const bool centered = node.kind == SC_WIDGET_PLAIN_BUTTON || node.kind == SC_WIDGET_ICON;
        const int x = r.x + (centered ? (r.w - 32) / 2 : 8);
        expression::drawDrawerIcon(s, node.text, {int16_t(x), int16_t(r.y + (r.h - 32) / 2)}, enabled);
    }
}
} // namespace

struct Display::Projection {
    expression::WidgetTree tree{};
    expression::DrawerModel* model{};
    std::unique_ptr<thumbnail::Image> thumbnail;
    uint32_t thumbnailRevision{};
    PasswordKeys passwordKeys;
    uint16_t keyNode{};
    uint32_t submitEvent{};
    bool keyCaptured{};
    int scrollX{}, scrollY{};
    bool trackingScroll{}, scrolled{}, pixelScroll{};
    uint32_t session{}, revision{};
    uint16_t dragged{}, pressedButton{}, preview{};
    int pressX{}, pressY{}, lastPercent{-1};
    int drawerEdge = expression::drawerHiddenX;
    int originY{44};
    bool launcher{};
    uint32_t appRevision{};
    int listPressed{-1}, listScroll{};
    Rect dirty{};
    std::array<Rect, SC_WIDGET_LIMIT> bounds{}, visible{};
    std::array<uint8_t, SC_WIDGET_LIMIT> order{};

    Rect viewport() const { return {0, 0, 320, 240 - originY}; }

    void layout(uint16_t changed) {
        for (unsigned i = 0; i < tree.count; ++i) {
            const auto& n = tree.nodes[i];
            auto r = n.bounds;
            const Rect parent = n.parent ? bounds[n.parent - 1] : viewport();
            bounds[i] = {parent.x + r.x, parent.y + r.y, r.width, r.height};
            const Rect clip = n.parent ? visible[n.parent - 1] : viewport();
            if (changed & (1u << i)) {
                dirty.include(visible[i]);
                dirty.include(bounds[i].intersect(clip));
            }
            visible[i] = bounds[i].intersect(clip);
            if (n.kind == SC_WIDGET_PASSWORD && !keyNode) {
                keyNode = n.id;
                passwordKeys.mount(r.width, r.height);
            }
        }
        // Parents precede children in the ABI, but siblings may have been added
        // before their older sibling's children. Paint each subtree together.
        unsigned next = 0;
        auto visit = [&](auto& self, unsigned parent) -> void {
            for (unsigned i = parent; i < tree.count; ++i)
                if (tree.nodes[i].parent == parent) {
                    order[next++] = i;
                    self(self, i + 1);
                }
        };
        visit(visit, 0);
    }

    const sc_widget* hit(int x, int y) const {
        for (unsigned k = tree.count; k; --k) {
            unsigned i = order[k - 1];
            const auto& n = tree.nodes[i];
            if (!visible[i].contains(x, y))
                continue;
            if (sc_widget_is_slider(n.kind) || sc_widget_is_button(n.kind)) {
                if ((tree.disabledButtons & (1u << i)) || (n.kind == SC_WIDGET_LEVEL_ROW && !n.color))
                    return nullptr;
                return &n;
            }
        }
        return nullptr;
    }

    void paint(Surface band, unsigned i) const {
        const auto s = clipped(band, visible[i]);
        if (!s.pixels)
            return;
        const auto& n = tree.nodes[i];
        const auto r = bounds[i];
        const bool pressed = n.id == pressedButton && !(tree.disabledButtons & (1u << i));
        if (sc_widget_is_label(n.kind)) {
            const Font font = n.kind == SC_WIDGET_BRAND_TEXT ? Font::brand
                              : n.kind == SC_WIDGET_TEXT     ? Font::widget
                                                             : Font::settings;
            const bool wrap = n.kind == SC_WIDGET_PARAGRAPH;
            drawText(s, r.x, r.y - int(wrap), r.w, r.h + int(wrap), tree.text(i), n.color, font,
                     wrap || n.kind == SC_WIDGET_LEFT_TEXT, tree.lineHeights[i], wrap);
        } else if (n.kind == SC_WIDGET_LEVEL_ROW) {
            drawLevel(s, r, n);
        } else if (n.kind == SC_WIDGET_STYLED_BOX || n.kind == SC_WIDGET_STYLED_BUTTON) {
            drawBox(s, r, n, pressed);
        } else if (sc_widget_is_button(n.kind) || n.kind == SC_WIDGET_ICON) {
            drawButton(s, r, n, pressed, !(tree.disabledButtons & (1u << i)));
        } else if (sc_widget_is_slider(n.kind) || n.kind == SC_WIDGET_SEEK_DISABLED) {
            drawSlider(s, r, n.kind, preview == n.id ? lastPercent : n.color);
        } else if (n.kind == SC_WIDGET_PASSWORD) {
            passwordKeys.draw(s, r.x, r.y);
        } else if (n.kind == SC_WIDGET_IMAGE64) {
            if (thumbnail && n.id == tree.imageNode)
                for (int y = 0; y < s.height; ++y)
                    std::copy_n(&thumbnail->pixels[(s.originY + y - r.y) * 64 + s.originX - r.x], s.width,
                                s.pixels + y * s.stride);
        } else if (n.kind == SC_WIDGET_STENCIL) {
            for (unsigned j = 0; j < sizeof(n.text); j += sizeof(sc_widget_span)) {
                sc_widget_span span;
                std::memcpy(&span, n.text + j, sizeof(span));
                if (!span.width)
                    break;
                fill(s, {r.x + span.x, r.y + span.y, span.width, span.height}, n.color);
            }
        } else {
            fill(s, r, n.kind == SC_WIDGET_SCROLL_REGION && n.color == 1 ? 0x1082 : n.color);
        }
    }
};

Display::Display() = default;
Display::~Display() = default;
void Display::reset() {
    view_.reset();
}
uint32_t Display::session() const {
    return view_ ? view_->session : 0;
}
int Display::originY() const {
    return view_ ? view_->originY : 44;
}
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
const sc_widget* Display::presentedNode(unsigned i) const {
    return view_ && i < view_->tree.count ? &view_->tree.nodes[i] : nullptr;
}
#endif
void Display::beginScroll(int x, int y) {
    if (!view_)
        return;
    auto& v = *view_;
    v.scrolled = v.trackingScroll = false;
    if (v.drawerEdge != expression::drawerHiddenX || x < 0 || x >= 320 || y < 0 || y >= 240 - v.originY)
        return;
    for (unsigned i = 0; i < v.tree.count; ++i) {
        if (v.tree.nodes[i].kind != SC_WIDGET_SCROLL_REGION)
            continue;
        if (!v.visible[i].contains(x, y))
            continue;
        v.scrollX = x;
        v.scrollY = y;
        v.pixelScroll = v.tree.nodes[i].color == 1;
        v.trackingScroll = true;
        return;
    }
}
int Display::moveScroll(int x, int y) {
    if (!view_ || !view_->trackingScroll)
        return 0;
    auto& v = *view_;
    const int dy = v.scrollY - y;
    if (v.pixelScroll) {
        if (!v.scrolled && std::abs(dy) < 8)
            return 0;
        v.scrolled = true;
        v.scrollY = y;
        return std::clamp(dy, -239, 239);
    }
    if (!v.scrolled && std::abs(x - v.scrollX) > 12 && std::abs(x - v.scrollX) > std::abs(dy)) {
        v.trackingScroll = false;
        return 0;
    }
    int rows = std::clamp(dy / SC_WIDGET_SCROLL_PIXELS, -15, 15);
    if (rows) {
        v.scrollY -= rows * SC_WIDGET_SCROLL_PIXELS;
        v.scrolled = true;
    }
    return rows;
}
uint32_t Display::scrollEvent(int delta) const {
    return uint32_t((view_ && view_->pixelScroll ? SC_WIDGET_PIXEL_SCROLL_ZERO : SC_WIDGET_SCROLL_ZERO) +
                    delta);
}
bool Display::endScroll() {
    if (!view_)
        return false;
    view_->trackingScroll = false;
    const bool consumed = view_->scrolled;
    view_->scrolled = false;
    return consumed;
}
uint16_t Display::button(uint32_t owner, int x, int y) const {
    if (!owner || !view_ || view_->session != owner || x < 0 || x >= 320 || y < 0 || y >= 240 - originY())
        return 0;
    const auto* node = view_->hit(x, y);
    return node && sc_widget_is_button(node->kind) ? node->id : 0;
}
uint16_t Display::buttonPointer(Drag phase, int x, int y, bool enabled) {
    if (!view_)
        return 0;
    auto& v = *view_;
    if (phase == Drag::begin && enabled) {
        v.pressedButton = button(v.session, x, y);
        v.pressX = x;
        v.pressY = y;
        if (v.pressedButton)
            v.dirty.include(v.visible[v.pressedButton - 1]);
        return 0;
    }
    const auto id = v.pressedButton;
    if (!id)
        return 0;
    const auto kind = v.tree.nodes[id - 1].kind;
    const bool moved =
        kind == SC_WIDGET_FLAT_BUTTON ? std::abs(x - v.pressX) + std::abs(y - v.pressY) > 12
        : kind == SC_WIDGET_LEVEL_ROW
            ? std::abs(y - v.pressY) >= 8
            : kind != SC_WIDGET_BUTTON && (std::abs(x - v.pressX) > 8 || std::abs(y - v.pressY) > 8);
    if (phase == Drag::move && enabled && !moved)
        return 0;
    v.dirty.include(v.visible[id - 1]);
    v.pressedButton = 0;
    return phase == Drag::end && enabled && !moved && button(v.session, x, y) == id ? id : 0;
}
uint32_t Display::slide(Drag phase, int x, int y, bool enabled) {
    if (!view_)
        return 0;
    auto& v = *view_;
    if (!enabled) {
        if (!v.dragged)
            return 0;
        auto id = v.dragged;
        v.dragged = 0;
        auto percent = v.tree.nodes[id - 1].color;
        v.preview = 0;
        v.dirty.include(v.visible[id - 1]);
        return SC_WIDGET_SLIDE_BASE + (unsigned(id) << 8) + percent;
    }
    if (phase == Drag::begin) {
        v.dragged = 0;
        const auto* n = v.hit(x, y);
        if (n && sc_widget_is_slider(n->kind)) {
            if (v.preview)
                v.dirty.include(v.visible[v.preview - 1]);
            v.lastPercent = -1;
            v.dragged = n->id;
        }
    }
    if (!v.dragged)
        return 0;
    const auto& r = v.bounds[v.dragged - 1];
    const int margin = inset(v.tree.nodes[v.dragged - 1].kind);
    const int track = r.w - 2 * margin;
    const int p = (std::clamp(x - r.x - margin, 0, track) * 100 + track / 2) / track;
    const unsigned id = v.dragged;
    if (phase == Drag::end)
        v.dragged = 0;
    else if (p == v.lastPercent)
        return 0;
    v.preview = id;
    v.dirty.include(v.visible[id - 1]);
    v.lastPercent = p;
    return SC_WIDGET_SLIDE_BASE + (id << 8) + (phase == Drag::end ? 128 : 0) + unsigned(p);
}
bool Display::keyboardPointer(bool down, int x, int y, bool enabled, uint16_t& confirm) {
    if (!view_ || !view_->keyNode)
        return false;
    auto& v = *view_;
    const bool inside = v.visible[v.keyNode - 1].contains(x, y);
    if (!v.keyCaptured && (!down || !enabled || !inside))
        return false;
    v.keyCaptured = down && enabled;
    const auto& r = v.bounds[v.keyNode - 1];
    if (v.passwordKeys.pointer(down, x - r.x, y - r.y, enabled && inside))
        confirm = v.keyNode;
    if (v.passwordKeys.changed())
        v.model->updatePassword(v.session, v.keyNode, v.passwordKeys.text());
    return true;
}
bool Display::deferPasswordSubmit(uint32_t owner, uint32_t event) {
    if (!view_ || !view_->keyNode || view_->session != owner)
        return false;
    const auto confirm = view_->tree.nodes[view_->keyNode - 1].color;
    constexpr uint32_t tap = SC_WIDGET_TAP_BASE;
    if (event != tap + view_->keyNode && (!confirm || event != tap + confirm))
        return false;
    if (!view_->submitEvent && !view_->passwordKeys.dismissed()) {
        view_->submitEvent = event;
        view_->passwordKeys.dismiss();
    }
    return true;
}
uint32_t Display::completedPasswordSubmit() const {
    return view_ && view_->passwordKeys.dismissed() ? view_->submitEvent : 0;
}
void Display::acknowledgePasswordSubmit() {
    if (view_)
        view_->submitEvent = 0;
}
bool Display::draw(expression::DrawerModel& model, const expression::DrawerSnapshot& screen, uint16_t* pixels,
                   size_t bytes, bool invalidate, void* output, Flush flush) {
    const bool launcher = screen.screen == expression::ScreenKind::launcher;
    if ((!launcher && (!screen.mainSession || !screen.widgetRevision)) || !flush || !pixels ||
        bytes < 320 * sizeof(uint16_t))
        return false;
    const int top = screen.fullScreen ? 0 : 44;
    if (!view_ || view_->launcher != launcher || view_->session != screen.mainSession ||
        view_->originY != top) {
        view_.reset(new (std::nothrow) Projection);
        if (!view_)
            return false;
        view_->launcher = launcher;
        view_->session = screen.mainSession;
        view_->originY = top;
        view_->model = &model;
        view_->dirty = view_->viewport();
    }
    auto& v = *view_;
    if (invalidate || v.drawerEdge != screen.drawerEdge)
        v.dirty = v.viewport();
    else if (screen.drawerEdge < 320)
        v.dirty.include({screen.drawerEdge, 0, 320 - screen.drawerEdge, 240 - top});
    v.drawerEdge = screen.drawerEdge;
    if (launcher) {
        if (v.appRevision != screen.appRevision || v.listScroll != screen.listScroll) {
            v.appRevision = screen.appRevision;
            v.listScroll = screen.listScroll;
            v.dirty = v.viewport();
        }
        if (v.listPressed != screen.listPressed) {
            for (int i : {v.listPressed, screen.listPressed})
                if (i >= 0)
                    v.dirty.include(Rect{0, 8 + i * 44 - v.listScroll, 320, 44}.intersect(v.viewport()));
            v.listPressed = screen.listPressed;
        }
    } else if (v.revision != screen.widgetRevision) {
        uint16_t changed{};
        if (!model.copyWidgets(screen.mainSession, screen.widgetRevision, v.tree, &changed))
            return false;
        if (!v.dragged && v.preview) {
            v.dirty.include(v.visible[v.preview - 1]);
            v.preview = 0;
        }
        v.layout(changed);
        if (v.tree.imageNode && v.tree.imageRevision != v.thumbnailRevision) {
            if (!v.thumbnail)
                v.thumbnail.reset(new (std::nothrow) thumbnail::Image);
            if (!v.thumbnail || !model.copyThumbnail(v.session, v.tree.imageRevision, *v.thumbnail))
                return false;
            v.thumbnailRevision = v.tree.imageRevision;
        }
        v.revision = screen.widgetRevision;
    }
    if (v.keyNode && v.passwordKeys.tick())
        v.dirty.include(v.visible[v.keyNode - 1]);
    const auto area = v.dirty;
    if (area.empty())
        return true;
    const int rows = std::min<size_t>(area.h, bytes / (sizeof(uint16_t) * area.w));
    for (int y = area.y; y < area.y + area.h; y += rows) {
        Surface band{pixels, area.w, std::min(rows, area.y + area.h - y), area.w, area.x, y};
        if (!launcher) {
            fill(band, {band.originX, band.originY, band.width, band.height}, 0xffff);
            for (unsigned i = 0; i < v.tree.count; ++i)
                v.paint(band, v.order[i]);
        }
        band.originY += top;
        if (launcher)
            expression::drawDrawerBase(band, screen);
        flush(output, band);
    }
    v.dirty = {};
    return true;
}
} // namespace stackchan::widgets
