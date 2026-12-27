#include "installed_mod.hpp"
#include "stackchan/drawer_model.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace stackchan;

static void drawerDragContract() {
    using expression::DrawerMove;
    expression::DrawerModel model;
    std::array<sc_drawer_button, 12> buttons{};
    for (unsigned i = 0; i < buttons.size(); ++i) {
        buttons[i].action_id = i + 1;
        std::snprintf(buttons[i].key, sizeof(buttons[i].key), "row%u", i);
        std::snprintf(buttons[i].label, sizeof(buttons[i].label), "Row %u", i);
    }
    assert(model.setDrawerButtons(buttons.data(), sizeof(buttons)));
    model.openDrawer();
    animation::Command cmd;
    for (unsigned slot = 0; slot < model.timelines.capacity; ++slot) {
        if (!model.timelines.snapshot(slot, cmd) || cmd.owner != animation::Owner::host)
            continue;
        auto values = cmd.values;
        values[0] = expression::drawerOpenX;
        assert(model.timelines.publish(slot, cmd, values, false));
    }
    model.tick(180);
    auto shown = model.snapshot();
    assert(shown.opened && shown.drawerEdge == expression::drawerOpenX);
    assert(model.moveOpenDrawer(210, 30, shown) == DrawerMove::ignored);
    model.touchBegin(210, 160);
    assert(model.moveOpenDrawer(210, 60, shown) == DrawerMove::changed && shown.scroll == 100);
    assert(model.moveOpenDrawer(210, 158, shown) == DrawerMove::changed && shown.scroll == 2);
    assert(model.moveOpenDrawer(210, 160, shown) == DrawerMove::changed && shown.scroll == 0);
    assert(model.moveOpenDrawer(210, 70, shown) == DrawerMove::changed && shown.scroll == 90);
    assert(model.moveOpenDrawer(210, 70, shown) == DrawerMove::unchanged);
    std::strcpy(buttons[3].label, "Updated");
    assert(model.addDrawerButton(&buttons[3], sizeof(buttons[3])));
    assert(model.moveOpenDrawer(210, 70, shown) == DrawerMove::changed);
    assert(!std::strcmp(shown.buttons[3].label, "Updated"));
    assert(model.moveOpenDrawer(210, 70, shown) == DrawerMove::unchanged);
    constexpr int left = expression::drawerOpenX, panelWidth = 320 - left;
    std::vector<uint16_t> full(320 * 240, 0xffff), partial(panelWidth * 240, 0xffff);
    expression::drawDrawerOverlay({full.data(), 320, 240, 320, 0, 0}, shown);
    for (int top = 0; top < 240; top += 60)
        expression::drawDrawerOverlay(
            {partial.data() + top * panelWidth, panelWidth, 60, panelWidth, left, top}, shown);
    for (int y = 0; y < 240; ++y)
        assert(std::equal(partial.begin() + y * panelWidth, partial.begin() + (y + 1) * panelWidth,
                          full.begin() + y * 320 + left));
    std::vector<uint16_t> clipped(320 * 240);
    for (unsigned design = 0; design <= unsigned(expression::FaceDesign::imageAvatar); ++design) {
        std::fill(full.begin(), full.end(), 0);
        std::fill(clipped.begin(), clipped.end(), 0);
        const expression::Surface whole{full.data(), 320, 240, 320}, visible{clipped.data(), left, 240, 320},
            composite{clipped.data(), 320, 240, 320};
        auto draw = [&](expression::Surface face) {
            expression::drawFaceDesign(face, expression::FaceDesign(design), Emotion::happy, .8f, .6f, .4f);
            expression::drawHandAnimation(face, "clap", 300);
            expression::drawHandProp(face, "guitar", 300);
            expression::drawEmoticon(face, "heart", 300);
        };
        draw(whole);
        draw(visible);
        expression::drawDrawerBase(whole, shown);
        expression::drawDrawerBase(composite, shown);
        expression::drawDrawerOverlay(whole, shown);
        expression::drawDrawerOverlay(composite, shown);
        assert(full == clipped);
    }
    const auto released = model.touchEnd(210, 70);
    assert(!released.event && !released.actionId);
    assert(model.moveOpenDrawer(210, 80, shown) == DrawerMove::ignored);
    model.closeDrawer();
    assert(model.moveOpenDrawer(210, 80, shown) == DrawerMove::ignored);
}
void drawerChoicesContract(InstalledMod& mod, expression::DrawerModel& drawer) {
    drawerDragContract();
    static_assert(sizeof(sc_drawer_button) == 116);
    struct {
        sc_drawer_item item;
        sc_drawer_option options[2];
    } invalid{{{7, "face", "Replacement", ""}, SC_DRAWER_CHOICE, 0, 2, "a"},
              {{"a", "A", 0, 0}, {"a", "Duplicate", 0, 0}}};
    assert(drawer.addDrawerItem(&invalid, sizeof(invalid)) == SC_INVALID);
    assert(drawer.addDrawerItem(&invalid, sizeof(invalid) - 1) == SC_INVALID);
    assert(!std::strcmp(drawer.snapshot().buttons[0].label, "Face"));
    assert(drawer.snapshot().count == 3);
    auto begin = [&] {
        drawer.openDrawer();
        animation::Command cmd;
        for (unsigned slot = 0; slot < drawer.timelines.capacity; ++slot) {
            if (!drawer.timelines.snapshot(slot, cmd) || cmd.owner != animation::Owner::host)
                continue;
            auto values = cmd.values;
            values[0] = expression::drawerOpenX;
            assert(drawer.timelines.publish(slot, cmd, values, false));
            drawer.tick(180);
            return;
        }
        assert(false);
    };
    auto tap = [&](int y) {
        drawer.touchBegin(210, y);
        return drawer.touchEnd(210, y);
    };
    auto choose = [&](int y) {
        assert(!tap(25).event && drawer.snapshot().drawerPage == 0);
        return tap(y).event;
    };
    auto log = [&](const char* value) {
        assert(std::strcmp(drawer.snapshot().buttons[2].label, value) == 0);
    };
    begin();
    const auto first = choose(60);
    const auto second = choose(110);
    assert(first != second && drawer.snapshot().items[0].selected == 1);
    mod.touchEnded(first);
    log("a");
    mod.touchEnded(second);
    log("b");
    assert(!choose(22));
    auto toggle = tap(55);
    assert(toggle.actionId == 8 && !drawer.snapshot().items[1].active);
    mod.touchEnded(SC_DRAWER_ACTION_BASE + toggle.actionId);
    assert(drawer.snapshot().items[1].active);
    const auto stale = choose(60);
    auto saved = drawer.snapshot();
    drawer.touchBegin(210, 25);
    mod.touchEnded(SC_DRAWER_ACTION_BASE + 9);
    auto interrupted = drawer.touchEnd(210, 25);
    assert(!interrupted.event && !interrupted.actionId && drawer.snapshot().drawerPage == -1);
    mod.touchEnded(stale);
    log("b");
    mod.close();
    assert(mod.start() == mod_loader::Installed::loaded);
    mod.touchEnded(second);
    log("None");
    assert(!std::strcmp(saved.items[0].spec->options[1].label, "Second"));
}
