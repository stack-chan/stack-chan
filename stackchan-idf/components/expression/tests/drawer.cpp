#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
using namespace stackchan::expression;

int main() {
    DrawerModel menu;
    sc_drawer_button one{10, "one", "Volume", "volume"}, two{20, "two", "戻る", "back"};
    assert(menu.addDrawerButton(&one, sizeof(one)));
    menu.touchBegin(200, 24);
    assert(!menu.touchEnd(200, 24).consumed);
    menu.openDrawer();
    assert(menu.addDrawerButton(&two, sizeof(two)));
    menu.touchBegin(180, 54);
    auto hit = menu.touchEnd(180, 54);
    assert(hit.consumed && hit.actionId == 20);
    std::array<uint16_t, 320 * 44> stripe{};
    auto draw = [&] { drawDrawer(Surface{stripe.data(), 320, 44, 320, 0, 44}, menu.snapshot()); };
    draw();
    assert(std::find(stripe.begin() + 196 + 320 * 17, stripe.begin() + 320 * 31, 0xffff) !=
           stripe.begin() + 320 * 31);
    auto japaneseTextPixels = 0;
    for (int y = 0; y < 44; ++y)
        for (int x = 196; x < 308; ++x)
            if (stripe[y * 320 + x] == 0xffff)
                ++japaneseTextPixels;
    assert(japaneseTextPixels > 0);
    for (int y = 0; y < 44; ++y)
        for (int x = 0; x < 160; ++x)
            assert(stripe[y * 320 + x] == 0);
    auto invalid = one;
    std::memset(invalid.key, '!', sizeof(invalid.key));
    const sc_drawer_button badSet[]{two, invalid};
    assert(!menu.setDrawerButtons(badSet, sizeof(badSet)));
    assert(menu.snapshot().count == 2);
    invalid = one;
    invalid.label[0] = char(0xff);
    assert(!menu.addDrawerButton(&invalid, sizeof(invalid)));
    menu.touchBegin(200, 20);
    menu.touchMove(200, 40);
    assert(menu.touchEnd(200, 40).actionId == 0);
    menu.touchBegin(90, 90);
    hit = menu.touchEnd(90, 90);
    assert(hit.consumed && !menu.snapshot().opened);
    one.action_id = 30;
    assert(menu.addDrawerButton(&one, sizeof(one)) && menu.snapshot().count == 2);
    assert(menu.removeDrawerButton("two"));
    menu.openDrawer();
    menu.touchBegin(180, 20);
    assert(menu.touchEnd(180, 20).actionId == 30);
    assert(menu.setDrawerButtons(nullptr, 0));
    for (int i = 0; i < 12; ++i) {
        sc_drawer_button row{unsigned(i + 1), "row", "Row", "clock"};
        row.key[3] = 'A' + i;
        assert(menu.addDrawerButton(&row, sizeof(row)));
    }
    menu.touchBegin(200, 200);
    menu.touchMove(200, 24);
    assert(menu.touchEnd(200, 24).actionId == 0);
    menu.touchBegin(200, 24);
    assert(menu.touchEnd(200, 24).actionId == 5);
    menu.reset();
    assert(!menu.snapshot().opened && menu.snapshot().count == 0);
}
