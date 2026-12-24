#pragma once
#include "stackchan/drawer_model.hpp"
#include <array>
#include <cassert>

namespace stackchan::expression::test {
inline uint32_t panelCrc(const DrawerSnapshot& state) {
    std::array<uint16_t, 160 * 8> band{};
    uint32_t crc = 0xffffffff;
    for (int y = 0; y < 240; y += 8) {
        drawDrawerOverlay({band.data(), 160, 8, 160, 160, y}, state,
                          false); // XS reference predates submenu headings.
        for (unsigned pixel : band) {
            for (unsigned byte : {pixel & 255, pixel >> 8}) {
                crc ^= byte;
                for (unsigned bit = 0; bit < 8; ++bit)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
            }
        }
    }
    return ~crc;
}

inline void drawerKindsPixels(DrawerModel& model) {
    sc_drawer_button play{1, "plain", "Play", "play"};
    struct Pair {
        sc_drawer_item item;
        sc_drawer_option options[2];
    };
    Pair faces{{{2, "face", "Face", ""}, SC_DRAWER_CHOICE, 0, 2, "normal"},
               {{"normal", "Normal", 0, 0}, {"side", "Side", 0, 0}}};
    Pair colors{{{3, "ink", "Color Scheme", ""}, SC_DRAWER_SWATCH, 0, 2, "light"},
                {{"light", "Light", 0xffff, 1}, {"dark", "Dark", 0, 1}}};
    sc_drawer_item look{{4, "follow", "Look Around", ""}, SC_DRAWER_TOGGLE, 0, 0, ""};
    assert(model.addDrawerButton(&play, sizeof(play)));
    assert(model.addDrawerItem(&faces, sizeof(faces)) == SC_OK);
    assert(model.addDrawerItem(&colors, sizeof(colors)) == SC_OK);
    assert(model.addDrawerItem(&look, sizeof(look)) == SC_OK);
    auto tap = [&](int y) {
        model.touchBegin(220, y);
        return model.touchEnd(220, y);
    };
    // Right 160x240 RGB565 pixels captured from c8fc50f1's XS Drawer after each touch.
    assert(panelCrc(model.snapshot()) == 0xb8d02fc1);
    tap(52);
    assert(panelCrc(model.snapshot()) == 0x00047828);
    tap(12);
    assert(panelCrc(model.snapshot()) == 0xb8d02fc1);
    tap(52);
    tap(110);
    assert(panelCrc(model.snapshot()) == 0xbecee52f);
    tap(108);
    assert(panelCrc(model.snapshot()) == 0xa4862479);
    tap(110);
    assert(panelCrc(model.snapshot()) == 0x8119228b);
    assert(tap(164).actionId == look.button.action_id);
    assert(panelCrc(model.snapshot()) == 0x8119228b);
    assert(model.setDrawerButtonState({"follow", 1}));
    assert(panelCrc(model.snapshot()) == 0xe61d0b40);
}
} // namespace stackchan::expression::test
