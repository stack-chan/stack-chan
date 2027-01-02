#pragma once
#include "../../../libraries/shapoui/shapoui.hpp"
#include "stackchan/balloon_model.hpp"
#include "stackchan/drawer_model.hpp"

namespace stackchan::views {
using expression::DrawerSnapshot;
using expression::Surface;
using expression::BarPart;
using expression::BalloonLayout;

enum class Layer : uint8_t { Group, Face, Speech, Caption, FaceButton, Badges, Content, Bar, Panel, Row, Heading };

struct Part : shapoui::Component {
    Layer layer;
    unsigned index;
};

// A frame borrows its text, image and animation state from the host.
class Components {
    // Avatar (3), button, badges, content, bar (6), drawer (3 + at most 7 visible rows).
    static constexpr unsigned capacity = 24;
    shapoui::ComponentTree<capacity, Part> tree_;
    shapoui::Projection<capacity> projection_;

  public:
    void clear() { tree_.count = 0; }
    uint16_t add(Layer layer, uint16_t parent, int x, int y, int w, int h, unsigned index = 0,
                 uint8_t layout = SUI_STACK) {
        return tree_.append({{parent, {int16_t(x), int16_t(y), int16_t(w), int16_t(h)}, layout}, layer, index});
    }
    void project() {
        decltype(tree_)::Cursor cursor{};
        projection_.layout({0, 0, 320, 240}, tree_.count, [&](unsigned i) {
            const auto& n = tree_.nodes[i];
            const auto p = tree_.position(i, cursor);
            return shapoui::Node{n.parent, {p.x, p.y, n.bounds.width, n.bounds.height}, false};
        });
    }
    template<class Paint>
    void paint(Surface s, Paint paintPart) const {
        projection_.paint({s.pixels, s.width, s.height, s.stride, s.originX, s.originY},
                          [&](unsigned i, shapoui::Band band, shapoui::Rect r) {
            const auto& part = tree_.nodes[i];
            if (part.layer != Layer::Group)
                paintPart(part, Surface{band.pixels, band.width, band.height, band.stride, band.originX, band.originY}, r);
        });
    }
};

struct Avatar {
    bool custom, use3D;
    int reaction, effect;
    float eyelid, mouth;
    expression::Palette palette;
    expression::FaceMotion motion;
    int64_t ms;

    static void compose(Components& tree, const DrawerSnapshot& menu, const BalloonLayout& speech,
                        const BalloonLayout* caption, bool custom) {
        const bool face = menu.screen == expression::ScreenKind::face;
        const bool split = face && !custom && menu.opened && menu.drawerEdge == expression::drawerOpenX;
        const auto root = tree.add(Layer::Face, 0, 0, 0, split ? expression::drawerOpenX : 320, 240);
        if (!face)
            return;
        if (speech.lineCount)
            tree.add(Layer::Speech, root, speech.x, speech.y, speech.width, speech.height);
        if (caption)
            tree.add(Layer::Caption, root, caption->x, caption->y, caption->width, caption->height);
    }

    template<class Frame, class Renderer>
    void draw(Surface band, Frame& frame, Renderer& renderer) const {
        if (custom) frame.avatar->draw(band);
        else if (use3D) renderer.draw(band);
        else expression::drawFaceDesign(band, frame.design, frame.emotion, frame.leftEye * eyelid,
                                        frame.rightEye * eyelid, mouth, palette, motion);
        if (!use3D || reaction < 0)
            expression::drawHandAnimation(band, frame.hand.key(), ms - frame.hand.startMs, palette);
        if (!use3D)
            expression::drawHandPose(band, frame.trackedHands, palette);
        if (!use3D || reaction < 0)
            expression::drawHandProp(band, frame.prop.key(), ms - frame.prop.startMs, palette);
        if (!use3D || effect < 0)
            expression::drawEmoticon(band, frame.effect.key(), ms - frame.effect.startMs,
                                     frame.primary, frame.effectBounds);
    }
};

struct AppBar {
    static void compose(Components& tree, const DrawerSnapshot& menu) {
        const bool face = menu.screen == expression::ScreenKind::face;
        const bool status = face || menu.screen == expression::ScreenKind::main;
        if (status && !menu.appBarVisible) {
            if (face)
                tree.add(Layer::Bar, 0, 0, 0, 44, 44, unsigned(BarPart::Meter));
            return;
        }
        const auto bar = tree.add(Layer::Bar, 0, 0, 0, 320, 44, unsigned(BarPart::Background), SUI_ROW);
        auto cell = [&](BarPart part, int width) {
            tree.add(Layer::Bar, bar, 0, 0, width, 44, unsigned(part));
        };
        if (status) {
            cell(BarPart::Battery, 56);
            cell(BarPart::Connection, 24);
            cell(BarPart::Clock, 152);
            cell(BarPart::Apps, 44);
            cell(BarPart::Menu, 44);
        } else {
            cell(BarPart::Back, 44);
            cell(BarPart::Title, 276);
        }
    }
};

struct DrawerMenu {
    static void compose(Components& tree, const DrawerSnapshot& menu) {
        const int x = menu.drawerEdge;
        if (x >= 320)
            return;
        const int width = 320 - x;
        const auto panel = tree.add(Layer::Panel, 0, x, 0, width, 240);
        const bool submenu = menu.drawerPage >= 0;
        const int heading = submenu ? drawerRowHeight(menu, 0) : 0;
        const auto list = tree.add(Layer::Group, panel, 0, heading, width, 240 - heading);
        int y = -menu.scroll;
        for (unsigned i = submenu ? 1 : 0; i < drawerRowCount(menu) && y < 240 - heading; ++i) {
            const int h = drawerRowHeight(menu, i);
            if (y + h > 0)
                tree.add(Layer::Row, list, 0, y, width, h, i);
            y += h;
        }
        if (submenu)
            tree.add(Layer::Heading, panel, 0, 0, width, heading);
    }

    static void paint(const Part& part, Surface s, shapoui::Rect r, const DrawerSnapshot& menu) {
        if (part.layer == Layer::Panel)
            for (int y = 0; y < s.height; ++y)
                std::fill_n(s.pixels + y * s.stride, s.width, 0x2125);
        if (part.layer == Layer::Row)
            drawMenuRow(s, menu, part.index, r.y);
        if (part.layer == Layer::Heading)
            drawMenuHeading(s, menu, true);
    }
};

class MainView {
    Components tree_;

  public:
    void layoutPanel(const DrawerSnapshot& menu) {
        tree_.clear();
        DrawerMenu::compose(tree_, menu);
        tree_.project();
    }
    void layout(const DrawerSnapshot& menu, const BalloonLayout& speech, const BalloonLayout* caption, bool custom) {
        tree_.clear();
        Avatar::compose(tree_, menu, speech, caption, custom);
        const auto& b = menu.faceButton;
        if (menu.screen == expression::ScreenKind::face && b.token)
            tree_.add(Layer::FaceButton, 0, b.x, b.y, b.width, b.height);
        tree_.add(Layer::Badges, 0, 252, 8, 60, 28);
        if (menu.screen != expression::ScreenKind::face)
            tree_.add(Layer::Content, 0, 0, 44, 320, 196);
        AppBar::compose(tree_, menu);
        DrawerMenu::compose(tree_, menu);
        tree_.project();
    }
    void paintPanel(Surface band, const DrawerSnapshot& menu) const {
        tree_.paint(band, [&](const Part& part, Surface s, shapoui::Rect r) {
            DrawerMenu::paint(part, s, r, menu);
        });
    }

    template<class DrawAvatar, class DrawButton, class DrawBadges>
    void paint(Surface band, const DrawerSnapshot& menu, expression::DrawerUpdate update,
               const BalloonLayout& speech, const BalloonLayout* caption, expression::Palette palette,
               DrawAvatar avatar, DrawButton button, DrawBadges badges) const {
        tree_.paint(band, [&](const Part& part, Surface s, shapoui::Rect r) {
            switch (part.layer) {
            case Layer::Face: avatar(s); break;
            case Layer::Speech: drawBalloon(s, speech, palette); break;
            case Layer::Caption: drawBalloon(s, *caption, palette); break;
            case Layer::FaceButton: button(s); break;
            case Layer::Badges: badges(s); break;
            case Layer::Content: drawScreenContent(s, menu); break;
            case Layer::Bar: drawBarPart(s, menu, BarPart(part.index)); break;
            default:
                if (update == expression::DrawerUpdate::full)
                    DrawerMenu::paint(part, s, r, menu);
                break;
            }
        });
    }
};
} // namespace stackchan::views
