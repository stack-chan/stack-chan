#pragma once
#include "stackchan/mod.hpp"

namespace default_behavior {
using namespace stackchan;
struct SettingsHeader {
    static constexpr unsigned steps = 4;
    WidgetHandle back{};
    Status build(MainScreenHandle view, I18n& i18n, Text title, unsigned step) {
        if (step == 0)
            return view.screenBackground(0x1082).map([](WidgetHandle) { return Unit{}; });
        if (step == 1)
            return view.container({}, {0, 0, 320, 40}, 0x2125).map([](WidgetHandle) { return Unit{}; });
        if (step == 2) {
            auto item = view.actionButton({}, {0, 0, 40, 40}, MainScreenHandle::ButtonAppearance::plain,
                                          0x2125, "back");
            if (item.isErr())
                return Status::err(item.error());
            back = item.value();
            return Status::ok({});
        }
        MessageBuffer<96> buffer;
        auto text = i18n.localize(title, buffer);
        if (text.isErr())
            return Status::err(text.error());
        return view.leftLabel({}, {48, 0, 260, 40}, text.value()).map([](WidgetHandle) { return Unit{}; });
    }
};
} // namespace default_behavior
