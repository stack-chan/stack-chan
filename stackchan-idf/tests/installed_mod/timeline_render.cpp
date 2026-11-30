#include "stackchan_mod_installed.hpp"
#include "stackchan_timelines.hpp"
#include "stackchan_widgets.hpp"
#include <cassert>
#include <climits>
using namespace stackchan;
void timelineRenderContract() {
    expression::DrawerModel drawer;
    animation::Renderer renderer;
    auto& timelines = drawer.timelines;
    auto host = animation::Owner::host, mod = animation::Owner::mod;
    auto id = timelines.create(host, 0);
    auto tick = [&](uint32_t time) {
        renderer.tick(drawer, time);
        drawer.tick(time);
    };
    auto expect = [&](animation::Owner owner, uint32_t handle, unsigned lane, int32_t value, bool running) {
        sc_timeline_sample s{};
        assert(timelines.read(owner, handle, lane, s) && s.value == value && bool(s.running) == running);
    };
    assert(timelines.to(host, id, 160, 180));
    tick(100);
    tick(190);
    expect(host, id, 0, 120, true);
    assert(timelines.to(host, id, 0, 180));
    tick(191);
    expect(host, id, 0, 120, true);
    tick(281);
    expect(host, id, 0, 30, true);
    tick(370);
    expect(host, id, 0, 0, true);
    tick(371);
    expect(host, id, 0, 0, false);
    assert(!timelines.dispose(mod, id));
    assert(!lv_is_initialized());

    sc_mini_app_view screen{};
    assert(drawer.setMain(screen));
    auto scoped = drawer.createModTimeline(0, screen.handle);
    sc_widget button{screen.handle, 0, 0, SC_WIDGET_BUTTON, 0x1234, {0, 0, 20, 20}, {}};
    assert(drawer.createWidget(button) == SC_OK);
    assert(drawer.bindAnimation({scoped, screen.handle, 0, button.id, SC_TIMELINE_X, 0}));
    sc_timeline_step tracks[] = {{0, 0, 100, SC_TIMELINE_LINEAR, 100},
                                 {1, 25, 50, SC_TIMELINE_LINEAR, -50},
                                 {0, 120, 80, SC_TIMELINE_LINEAR, 20}};
    assert(timelines.play(mod, scoped, tracks, 3));
    tracks[2].offset_ms = 90;
    assert(!timelines.play(mod, scoped, tracks, 3));
    tick(400);
    tick(450);
    expect(mod, scoped, 0, 50, true);
    expect(mod, scoped, 1, -25, true);
    widgets::Display display;
    std::array<uint16_t, 320 * 30> scratch;
    auto flush = [](expression::Surface) {};
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(display.button(screen.handle, 60, 10) == button.id);
    tick(510);
    expect(mod, scoped, 0, 100, true);
    expect(mod, scoped, 1, -50, true);
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(!display.button(screen.handle, 60, 10) && display.button(screen.handle, 110, 10) == button.id);
    display.reset();
    assert(lv_is_initialized());
    tick(560);
    expect(mod, scoped, 0, 60, true);
    tick(600);
    expect(mod, scoped, 0, 20, false);
    assert(!lv_is_initialized());
    assert(timelines.to(mod, scoped, 160, 180));
    tick(800);
    drawer.closeMain(screen.handle);
    tick(810);
    sc_timeline_sample sample;
    assert(!timelines.read(mod, scoped, 0, sample) && !lv_is_initialized());
    auto explicitId = timelines.create(mod, 41);
    sc_timeline_step segments[] = {{0, 60, 80, SC_TIMELINE_LINEAR, 120},
                                   {1, 20, 60, SC_TIMELINE_LINEAR, -60},
                                   {0, 150, 20, SC_TIMELINE_LINEAR, 140}};
    sc_timeline_starts starts{3, {40, 60}};
    assert(timelines.play(mod, explicitId, segments, 3, starts));
    tick(1000);
    tick(1019);
    expect(mod, explicitId, 0, 41, true);
    expect(mod, explicitId, 1, 0, true);
    tick(1020);
    expect(mod, explicitId, 1, 60, true);
    tick(1050);
    expect(mod, explicitId, 1, 0, true);
    tick(1060);
    expect(mod, explicitId, 0, 40, true);
    tick(1100);
    expect(mod, explicitId, 0, 80, true);
    tick(1160);
    expect(mod, explicitId, 0, 130, true);
    assert(timelines.to(mod, explicitId, 0, 180));
    tick(1161);
    expect(mod, explicitId, 0, 130, true);
    tick(1251);
    expect(mod, explicitId, 0, 32, true);
    assert(timelines.dispose(mod, explicitId));
    auto global = drawer.createModTimeline(INT32_MIN, 0);
    assert(!timelines.to(mod, global, INT32_MAX, 30001));
    assert(timelines.to(mod, global, INT32_MAX, 30000, SC_TIMELINE_LINEAR));
    tick(UINT32_MAX - 1000);
    tick(uint32_t(UINT32_MAX - 1000 + 15000u));
    expect(mod, global, 0, 0, true);
    tick(uint32_t(UINT32_MAX - 1000 + 30000u));
    expect(mod, global, 0, INT32_MAX, false);
    assert(!timelines.to(host, global, 1, 1));
    timelines.disposeOwner(mod);
    assert(!timelines.read(mod, global, 0, sample) && timelines.read(host, id, 0, sample));
    assert(timelines.dispose(host, id));
    for (unsigned i = 1; i < animation::Timelines::capacity; ++i)
        assert(timelines.create(mod, 0));
    assert(!timelines.create(mod, 0));
    assert(timelines.create(host, 0));
}

void timelineGuestContract(InstalledMod& guest, expression::DrawerModel& drawer) {
    animation::Renderer renderer;
    auto session = drawer.currentMain();
    assert(session);
    auto frame = [&](uint32_t ms) {
        renderer.tick(drawer, ms);
        auto snapshot = drawer.snapshot();
        expression::WidgetTree tree{};
        assert(drawer.copyWidgets(session, snapshot.widgetRevision, tree) && tree.count == 2);
        return tree;
    };
    frame(100);
    assert(frame(190).nodes[1].bounds.x == 120);
    guest.touchEnded(SC_WIDGET_TAP_BASE + 2, session);
    assert(std::string(frame(191).nodes[0].text) == "Reverse");
    assert(frame(281).nodes[1].bounds.x == 30);
    guest.close();
    renderer.tick(drawer, 300);
    assert(!drawer.currentMain() && !lv_is_initialized());
}
