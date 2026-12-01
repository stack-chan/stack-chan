#include "../../../host/runtime/main_event.hpp"
#include "stackchan/mod.hpp"
#include <cassert>

extern unsigned nondet_uint();
using namespace stackchan;
namespace {
struct Display {
    uint32_t current{}, next{1}, text{};
    uint32_t currentMain() const { return current; }
    bool widgetButton(uint32_t id, uint16_t node) const { return id && id == current && node == 1; }
    bool widgetSlider(uint32_t id, uint16_t node) const { return id && id == current && node == 2; }
} display;
bool failOpen{}, failCurrent{}, failWrite{};
unsigned callbacks{}, closes{};
void draw(MainScreenHandle handle, Text text) {
    ++callbacks;
    handle.setText(text);
}
void close(void*) {
    ++closes;
}
void touch(void*, MainScreenHandle handle, uint16_t, uint16_t) {
    draw(handle, "x");
}
void tap(void*, MainScreenHandle handle, WidgetHandle) {
    draw(handle, "b");
}
void timeout(void*, MainScreenHandle handle) {
    draw(handle, "t");
}
void pixelScroll(void*, MainScreenHandle handle, int delta) {
    assert(delta == -239 || delta == 239);
    draw(handle, "p");
}
void slide(void*, MainScreenHandle handle, WidgetHandle node, unsigned value, bool released) {
    assert(node.session == handle.session && node.id == 2 && value <= 100);
    draw(handle, released ? "r" : "d");
}
} // namespace
extern "C" int32_t stackchan_call(uint32_t op, void* bytes, uint32_t) {
    switch (op) {
    case SC_MAIN_OPEN: {
        if (failOpen)
            return SC_INVALID;
        auto* view = static_cast<sc_mini_app_view*>(bytes);
        view->handle = display.current = display.next++;
        display.text = view->text[0];
        return SC_OK;
    }
    case SC_MAIN_CLOSE:
        if (display.current == *static_cast<uint32_t*>(bytes))
            display.current = 0;
        return SC_OK;
    case SC_MAIN_CURRENT:
        if (failCurrent)
            return SC_UNAVAILABLE;
        *static_cast<uint32_t*>(bytes) = display.current;
        return SC_OK;
    case SC_MAIN_TEXT: {
        auto* view = static_cast<sc_mini_app_view*>(bytes);
        if (failWrite || view->handle != display.current)
            return SC_INVALID;
        display.text = view->text[0];
        return SC_OK;
    }
    default:
        assert(false);
        return SC_INVALID;
    }
}
int main() {
    StackchanContext ctx{};
    Mod mod{};
    MainScreen screen{};
    screen.text = "r";
    screen.onClose = close;
    screen.onTouch = touch;
    screen.onTap = tap;
    screen.onTimeout = timeout;
    screen.onSlide = slide;
    screen.onPixelScroll = pixelScroll;
    const auto first = ctx.ui.setMain(screen);
    assert(first.isOk());
    const auto obsolete = first.value().session;
    failCurrent = nondet_uint() == 0;
    assert(first.value().close().isOk());
    failCurrent = false;
    failOpen = nondet_uint() == 0;
    if (ctx.ui.setMain(screen).isErr()) {
        assert(!display.current && failOpen);
        failOpen = false;
        assert(ctx.ui.setMain(screen).isOk());
    }
    const auto current = display.current;
    assert(current && current != obsolete && closes == 1);
    for (unsigned i = 0; i < 3; ++i) {
        const bool stale = nondet_uint() == 0;
        const auto kind = nondet_uint() % 6;
        const auto slider = SC_WIDGET_SLIDE_BASE + (2u << 8) + (kind == 5 ? 128u : 0u) + nondet_uint() % 101;
        const auto event = kind == 0   ? uint32_t(SC_MAIN_TOUCH_BASE)
                           : kind == 1 ? uint32_t(SC_WIDGET_TIMEOUT)
                           : kind == 2 ? uint32_t(SC_WIDGET_TAP_BASE + 1)
                           : kind == 3 ? uint32_t(SC_WIDGET_PIXEL_SCROLL_ZERO + (nondet_uint() % 2 ? -239 : 239))
                                       : slider;
        failCurrent = nondet_uint() == 0;
        failWrite = nondet_uint() == 0;
        const auto before = display.text, delivered = callbacks;
        if (ui::routeMainEvent(event, stale ? obsolete : current, &display) == ui::MainEvent::deliver)
            dispatch(mod, event);
        if (stale) {
            const bool unchanged = callbacks == delivered && display.text == before;
            if (kind == 0)
                assert(unchanged && "Stale touch reached replacement");
            else if (kind == 1)
                assert(unchanged && "Stale timer reached replacement");
            else if (kind == 2)
                assert(unchanged && "Stale button reached replacement");
            else if (kind == 3)
                assert(unchanged && "Stale pixel scroll reached replacement");
            else if (kind == 4)
                assert(unchanged && "Stale slider move reached replacement");
            else
                assert(unchanged && "Stale slider release reached replacement");
        } else {
            assert(callbacks == delivered + 1);
            assert(display.text == (failWrite ? before : uint32_t("xtbpdr"[kind])));
        }
        assert(display.current == current && closes == 1);
    }
}
