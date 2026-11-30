#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include "../sdk/include/stackchan/widget_abi.h"

namespace stackchan::ui {
enum class MainEvent : uint8_t { unrelated, deliver, discard };
template <class Drawer> MainEvent routeMainEvent(uint32_t event, uint32_t owner, const Drawer* drawer) {
    if (event == SC_MAIN_CHANGED)
        return MainEvent::deliver;
    if (event > SC_WIDGET_SLIDE_BASE && event <= SC_WIDGET_SLIDE_END) {
        const auto id = uint16_t((event - SC_WIDGET_SLIDE_BASE) >> 8);
        return drawer && (event & 127) <= 100 && drawer->widgetSlider(owner, id) ? MainEvent::deliver
                                                                                 : MainEvent::discard;
    }
    const bool tap = event > SC_WIDGET_TAP_BASE && event <= SC_WIDGET_TAP_END;
    const bool scroll =
        (event >= SC_WIDGET_SCROLL_ZERO - 15 && event <= SC_WIDGET_SCROLL_ZERO + 15) ||
        (event >= SC_WIDGET_PIXEL_SCROLL_ZERO - 239 && event <= SC_WIDGET_PIXEL_SCROLL_ZERO + 239);
    const bool touch = event >= SC_MAIN_TOUCH_BASE && event < SC_MAIN_TOUCH_BASE + (320u << 8);
    if (!tap && !scroll && !touch && event != SC_WIDGET_TIMEOUT)
        return MainEvent::unrelated;
    if (!drawer || !owner || owner != drawer->currentMain())
        return MainEvent::discard;
    if (tap && !drawer->widgetButton(owner, uint16_t(event - SC_WIDGET_TAP_BASE)))
        return MainEvent::discard;
    return MainEvent::deliver;
}
} // namespace stackchan::ui
