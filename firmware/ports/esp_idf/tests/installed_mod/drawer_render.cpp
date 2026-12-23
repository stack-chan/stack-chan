#include "stackchan_drawer_view.hpp"
#include "stackchan_timelines.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace stackchan;

namespace {
constexpr int panelX = expression::drawerOpenX;
constexpr int panelWidth = 320 - panelX;
constexpr int touchX = panelX + 60;
using Panel = std::array<uint16_t, panelWidth * 240>;

struct Fixture {
    expression::DrawerModel model;
    animation::Renderer timelines;
    widgets::DrawerView view;
    Panel lcd{};
    uint32_t time{};

    explicit Fixture(int count = 14) {
        for (int i = 0; i < count; ++i) {
            sc_drawer_button button{};
            button.action_id = 1 + i;
            std::snprintf(button.key, sizeof(button.key), "row%d", i);
            std::snprintf(button.label, sizeof(button.label), "Row %d", i);
            assert(model.addDrawerButton(&button, sizeof(button)));
        }
        if (count > 7) {
            struct {
                sc_drawer_item item;
                std::array<sc_drawer_option, SC_DRAWER_OPTION_LIMIT> options;
            } choice{{{8, "row7", "Face", ""}, SC_DRAWER_SWATCH, 0, SC_DRAWER_OPTION_LIMIT, "0"}, {}};
            for (unsigned i = 0; i < choice.options.size(); ++i) {
                auto& option = choice.options[i];
                std::snprintf(option.value, sizeof(option.value), "%u", i);
                std::snprintf(option.label, sizeof(option.label), "Choice %u", i);
                option.color = 0x1000 + i * 0x421;
                option.has_color = 1;
            }
            assert(model.addDrawerItem(&choice, sizeof(choice)) == SC_OK);
        }
        open();
    }

    void copyPanel(widgets::DrawerView::DirtyRows dirty = {0, 240}) {
        const auto state = model.snapshot();
        for (int y = dirty.first; y < dirty.end; y += 30)
            view.compose(
                {lcd.data() + y * panelWidth, panelWidth, std::min(30, dirty.end - y), panelWidth, panelX, y},
                state);
    }
    void frame() {
        assert(view.update(model.snapshot()));
        copyPanel();
    }
    void open() {
        model.openDrawer();
        timelines.tick(model, time);
        model.tick(time);
        time += 180;
        timelines.tick(model, time);
        model.tick(time);
        assert(model.snapshot().drawerEdge == panelX);
        frame();
    }
    expression::DrawerHit sample(bool down, int y, int x = touchX) {
        const auto hit = view.pointer(model, down, x, y);
        if (view.current(model))
            copyPanel(view.refresh(model.snapshot()));
        return hit;
    }
    expression::DrawerHit tap(int y) {
        assert(!sample(true, y).event);
        const auto hit = sample(false, y);
        frame();
        return hit;
    }
    int scroll() const { return model.snapshot().scroll; }
};

void noSelection(expression::DrawerHit hit) {
    assert(hit.consumed && !hit.event && !hit.actionId);
}

void dragAndNavigate() {
    Fixture f;
    assert(!f.view.refresh(f.model.snapshot()));
    assert(f.view.accepts(f.model.snapshot(), touchX, 100));
    assert(!f.view.accepts(f.model.snapshot(), panelX - 1, 100));
    noSelection(f.sample(true, 220));
    int scroll = 0;
    for (int y = 215; y >= 50; y -= 5) {
        const auto before = f.lcd;
        noSelection(f.sample(true, y));
        if (y < 215) {
            assert(f.scroll() == scroll + 5);
            assert(f.lcd != before);
        }
        scroll = f.scroll();
    }
    noSelection(f.sample(false, 50));
    noSelection(f.sample(true, 220));
    noSelection(f.sample(true, 85));
    assert(f.scroll() - scroll >= 125);
    noSelection(f.sample(false, 85));
    const int rootScroll = f.scroll();
    const int choiceY = 7 * 44 - rootScroll + 22;
    noSelection(f.tap(choiceY));
    assert(f.model.snapshot().drawerPage == 7 && f.scroll() == 0);

    const auto firstPage = f.lcd;
    noSelection(f.sample(true, 210));
    noSelection(f.sample(true, 90));
    noSelection(f.sample(false, 90));
    assert(f.scroll() > 100);
    assert(std::equal(firstPage.begin(), firstPage.begin() + 44 * panelWidth, f.lcd.begin()));
    assert(
        !std::equal(firstPage.begin() + 44 * panelWidth, firstPage.end(), f.lcd.begin() + 44 * panelWidth));
    noSelection(f.tap(20));
    assert(f.model.snapshot().drawerPage < 0 && f.scroll() == rootScroll);

    noSelection(f.tap(choiceY));
    const auto selection = f.tap(103);
    assert(selection.event > SC_DRAWER_SELECTION_BASE);
    sc_drawer_selection read{};
    read.token = selection.event - SC_DRAWER_SELECTION_BASE;
    assert(f.model.readDrawerSelection(read) && read.action_id == 8 && std::strcmp(read.value, "1") == 0);
    assert(f.model.snapshot().items[7].selected == 1 && f.scroll() == rootScroll);
    assert(f.model.drawerInputCurrent(selection.drawerRevision));
    noSelection(f.sample(false, 103));
    f.model.closeDrawer();
    assert(!f.model.drawerInputCurrent(selection.drawerRevision));
}

void edgeCases() {
    Fixture f(2);
    noSelection(f.sample(true, 20));
    noSelection(f.sample(true, 70));
    noSelection(f.sample(false, 70));
    assert(!f.scroll());
    noSelection(f.sample(true, 20));
    noSelection(f.sample(true, 20, touchX + 40));
    noSelection(f.sample(false, 20, touchX + 40));
    noSelection(f.sample(true, 20));
    noSelection(f.sample(true, 20, panelX - 1));
    noSelection(f.sample(false, 20));
    assert(f.tap(20).actionId == 1);
    noSelection(f.tap(150));

    noSelection(f.sample(true, 20));
    assert(f.model.removeDrawerButton("row0"));
    f.frame();
    noSelection(f.sample(false, 20));
    assert(f.tap(20).actionId == 2);

    noSelection(f.sample(true, 20));
    sc_mini_app_view screen{};
    assert(f.model.setMain(screen));
    noSelection(f.sample(false, 20));
    assert(f.model.snapshot().mainSession == screen.handle);
    f.open();
    assert(f.tap(20).actionId == 2);
    assert(f.model.touchBegin(panelX - 20, 60, false).consumed);
    noSelection(f.model.touchEnd(panelX - 20, 60));
    assert(!f.model.snapshot().opened);
}

void replay(int pollMs, int refreshMs) {
    Fixture f;
    int lastScroll = 0, changedAt = 0, presentedAt = 0, presentedScroll = 0;
    unsigned changedSamples = 0;
    std::vector<int> intervals, sampleToDraw, oldestCoordinate;
    for (int now = 0; now <= 400; ++now) {
        if (now % pollMs == 0) {
            const int scroll = f.scroll();
            noSelection(f.view.pointer(f.model, true, touchX, 220 - now / 2));
            if (f.scroll() != scroll) {
                assert(f.scroll() > scroll);
                ++changedSamples;
                changedAt = now;
                lastScroll = f.scroll();
            }
        }
        if (now % refreshMs == 0 && lastScroll != presentedScroll) {
            const auto before = f.lcd;
            const auto dirty = f.view.refresh(f.model.snapshot());
            assert(dirty);
            f.copyPanel(dirty);
            assert(f.lcd != before);
            sampleToDraw.push_back(now - changedAt);
            if (presentedAt) {
                intervals.push_back(now - presentedAt);
                oldestCoordinate.push_back(now - presentedAt - 2);
            }
            presentedAt = now;
            presentedScroll = lastScroll;
        }
    }
    noSelection(f.sample(false, 20));
    auto stats = [](std::vector<int>& values) {
        assert(!values.empty());
        std::sort(values.begin(), values.end());
        return std::array{values[(values.size() - 1) / 2], values[(95 * values.size() + 99) / 100 - 1]};
    };
    const auto interval = stats(intervals);
    const auto afterSample = stats(sampleToDraw);
    const auto coordinateAge = stats(oldestCoordinate);
    std::printf("virtual-ms poll=%d refresh=%d scroll_samples=%u pixel_updates=%zu interval_p50/p95=%d/%d "
                "latest_sample_to_pixels_p50/p95=%d/%d oldest_coordinate_age_p50/p95=%d/%d\n",
                pollMs, refreshMs, changedSamples, sampleToDraw.size(), interval[0], interval[1],
                afterSample[0], afterSample[1], coordinateAge[0], coordinateAge[1]);
    assert(interval[1] == std::max(pollMs, refreshMs));
}
} // namespace

void drawerRenderContract() {
    dragAndNavigate();
    edgeCases();
    replay(40, 40);
    replay(20, 40);
    replay(20, 20);
}
