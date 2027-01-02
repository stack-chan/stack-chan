#include "stackchan_widgets.hpp"
#include "../../../libraries/shapoui/shapoui.hpp"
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
using shapoui::Rect;

Surface surface(shapoui::Band b) {
    return {b.pixels, b.width, b.height, b.stride, b.originX, b.originY};
}

shapoui::Band bandOf(Surface s) {
    return {s.pixels, s.width, s.height, s.stride, s.originX, s.originY};
}

void fill(Surface s, Rect r, uint16_t color, uint8_t opacity = 255) {
    bandOf(s).fill(r, color, opacity);
}

shapoui::SliderStyle sliderStyle(uint16_t kind, int height) {
    if (kind == SC_WIDGET_SLIDER)
        return {12, (height - 4) / 2, 14, 22, 0x4a8b, 0x45fd, 0xffff};
    const uint16_t knob = kind == SC_WIDGET_SEEK ? 0x231d : 0x9517;
    return {8, 13, 8, 14, 0xcebc, 0x231d, knob};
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

struct Display::Projection : shapoui::Projection<SC_WIDGET_LIMIT> {
    expression::WidgetComponents tree{};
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
    Rect viewport() const { return {0, 0, 320, 240 - originY}; }

    bool syncLayout(uint16_t changed) {
        expression::WidgetComponents::Cursor cursor{};
        return layout(viewport(), tree.count, [&](unsigned i) {
            const auto& n = tree.nodes[i];
            const auto pos = tree.position(i, cursor);
            const auto r = n.bounds;
            if (n.kind == SC_WIDGET_PASSWORD && !keyNode) {
                keyNode = n.id;
                passwordKeys.mount(r.width, r.height);
            }
            return shapoui::Node{n.parent, {pos.x, pos.y, r.width, r.height}, bool(changed & (1u << i))};
        });
    }

    const sc_widget* controlAt(int x, int y) const {
        const unsigned i = hit(x, y, [&](unsigned index) {
            const auto kind = tree.nodes[index].kind;
            return sc_widget_is_slider(kind) || sc_widget_is_button(kind);
        });
        if (i == count || (tree.disabledButtons & (1u << i)))
            return nullptr;
        const auto& n = tree.nodes[i];
        return n.kind == SC_WIDGET_LEVEL_ROW && !n.color ? nullptr : &n;
    }

    void paintWidget(unsigned i, shapoui::Band canvas, Rect r) const {
        const auto s = surface(canvas);
        const auto& n = tree.nodes[i];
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
            sliderStyle(n.kind, r.h).paint(canvas, r, preview == n.id ? lastPercent : n.color);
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
    const auto* node = view_->controlAt(x, y);
    return node && view_->tree.accepts({owner, node->id, SUI_PRESS, 1, 0}) ? node->id : 0;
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
        return sc_slider_event({v.session, id, SUI_CHANGE, 0, percent});
    }
    if (phase == Drag::begin) {
        v.dragged = 0;
        const auto* n = v.controlAt(x, y);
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
    const int p = sliderStyle(v.tree.nodes[v.dragged - 1].kind, r.h).percentAt(r, x);
    const unsigned id = v.dragged;
    if (phase == Drag::end)
        v.dragged = 0;
    else if (p == v.lastPercent)
        return 0;
    v.preview = id;
    v.dirty.include(v.visible[id - 1]);
    v.lastPercent = p;
    const sui_event event{v.session, uint16_t(id), SUI_CHANGE, phase == Drag::end, p};
    return v.tree.accepts(event) ? sc_slider_event(event) : 0;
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
        if (!v.syncLayout(changed))
            return false;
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
    return v.render(pixels, bytes / sizeof(uint16_t), [&](shapoui::Band band) {
        if (!launcher) {
            band.fill(v.viewport(), 0xffff);
            v.paint(band, [&](unsigned i, shapoui::Band canvas, Rect r) { v.paintWidget(i, canvas, r); });
        }
        auto outputBand = surface(band);
        outputBand.originY += top;
        if (launcher)
            expression::drawDrawerBase(outputBand, screen);
        flush(output, outputBand);
    });
}
} // namespace stackchan::widgets
