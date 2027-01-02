#pragma once
#include "avatar_components.hpp"
#include "stackchan/drawer_model.hpp"

namespace stackchan::views {
struct FaceDamage {
    using State = AvatarComponents::State;
    AvatarComponents parts;
    expression::Palette palette{};
    void draw(expression::Surface dst) const { parts.draw(dst); }
    struct Bar {
        int hour, minute, battery;
        unsigned chat, meter, spinner, pressed;
        bool visible, apps;
        bool operator!=(const Bar& b) const {
            return hour != b.hour || minute != b.minute || battery != b.battery ||
                   chat != b.chat || meter != b.meter || spinner != b.spinner ||
                   pressed != b.pressed || visible != b.visible || apps != b.apps;
        }
    } bar{};
    shapoui::DirtyRegion<> region{{0,0,320,240}};
    bool valid = false; // SimpleFace components are current.
    bool wasViewport = false;

    template<class Paint, class Send>
    bool paint(uint16_t* pixels, int capacity, Paint draw, Send send) const {
        return region.render(pixels, capacity, [&](shapoui::Band b) {
            expression::Surface band{b.pixels, b.width, b.height, b.stride, b.originX, b.originY};
            std::fill_n(pixels, band.width * band.height, palette.secondary);
            draw(band);
            send(band);
        });
    }

    void begin(const expression::DrawerSnapshot& menu, expression::Palette colors, bool reset) {
        const Bar current{menu.hour,menu.minute,menu.batteryPercent,menu.chatState,menu.chatMeter,
                          menu.chatSpinner,unsigned(menu.pressedBarButton),menu.appBarVisible,menu.appCount != 0};
        region.clear();
        if (reset || palette.primary != colors.primary ||
            palette.secondary != colors.secondary)
            region.full();
        else if (current != bar)
            region.add({0,0,320,44});
        bar = current;
        palette = colors;
    }

    void viewport(const expression::DrawerSnapshot& menu, expression::Palette colors, shapoui::Rect dirty) {
        begin(menu, colors, !wasViewport);
        region.add(dirty);
        valid = false;
        wasViewport = true;
    }

    void update(const expression::DrawerSnapshot& menu, State next, bool supported,
                std::string_view animation = {}, uint32_t ms = 0,
                const expression::HandPairState& tracked = {}) {
        begin(menu, next.palette, !supported || !valid);
        wasViewport = false;
        if (supported)
            parts.update(next, animation, ms, tracked, region);
        valid = supported;
    }
};
} // namespace stackchan::views
