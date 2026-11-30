#include "stackchan/drawer_model.hpp"
#include "stackchan_mod_installed.hpp"
#include <cassert>
#include <cstring>

using namespace stackchan;
void drawerChoicesContract(InstalledMod& mod, expression::DrawerModel& drawer) {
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
