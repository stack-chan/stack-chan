#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t app = 0x55;
constexpr uint16_t rgb(uint32_t n) {
    return uint16_t(((n >> 8) & 0xf800) | ((n >> 5) & 0x7e0) | ((n >> 3) & 0x1f));
}
constexpr uint16_t background = rgb(0xf8fafc), ink = rgb(0x0f172a), muted = rgb(0x475569),
                   blue = rgb(0x2563eb), border = rgb(0xcbd5e1), secondary = rgb(0xe2e8f0);
constexpr Text labels[]{"Ocean", "Forest", "Sunset"};
constexpr Text messages[]{"Ocean selected", "Forest selected", "Sunset selected"};
constexpr uint16_t dimmed(uint16_t value) {
    constexpr unsigned alpha = 0xcc >> 3;
    auto channel = [=](unsigned shift, unsigned mask) {
        const unsigned source = (ink >> shift) & mask;
        const unsigned backdrop = (value >> shift) & mask;
        return ((source * alpha + backdrop * (31 - alpha) + 15) / 31) << shift;
    };
    return uint16_t(channel(11, 31) | channel(5, 63) | channel(0, 31));
}
enum class Action { none, ocean, forest, sunset, about, exit, close };
struct Node {
    WidgetRect bounds;
    uint16_t color;
    sc_widget_box_style style;
    Text label;
    Action action{};
};

constexpr sc_widget_box_style lettering(uint16_t foreground, bool left = false) {
    return {foreground, 0, 0, 0, 255, uint8_t(left), 0};
}
constexpr Node button(WidgetRect rect, Text label, Action action, bool primary = false) {
    const auto fill = primary ? blue : secondary;
    auto style = lettering(primary ? 0xffff : ink);
    style.pressed = primary ? rgb(0x1d4ed8) : border;
    return {rect, fill, style, label, action};
}
StackchanContext* context;
MainScreenHandle screen;
unsigned selected, built;
bool help, notice;
Action actions[SC_WIDGET_LIMIT + 1]{};
Node node(unsigned i) {
    if (i >= 4 && i < 7) {
        const unsigned row = i - 4;
        const bool chosen = row == selected;
        const uint16_t fill = chosen ? rgb(0xeff6ff) : 0xffff;
        return {{12, int16_t(68 + 30 * row), 296, 30},
                fill,
                {ink, chosen ? blue : border, fill, uint8_t(chosen ? 2 : 1), 255, 1, 28},
                labels[row],
                Action(unsigned(Action::ocean) + row)};
    }
    switch (i) {
    case 0:
        return {{0, 0, 320, 196}, background, lettering(ink), {}};
    case 1:
        return {{12, 6, 296, 24}, background, lettering(ink, true), "UI Playground"};
    case 2:
        return {{12, 30, 296, 28},
                notice ? rgb(0x0f172c) : background,
                lettering(notice ? 0xffff : muted, !notice),
                notice ? messages[selected] : Text{"Choose a theme color"}};
    case 3:
        return {{12, 62, 296, 1}, border, lettering(ink), {}};
    case 7:
        return {{20, int16_t(77 + 30 * selected), 12, 12}, blue, lettering(ink), {}};
    case 8:
        return button({12, 164, 108, 30}, "About", Action::about, true);
    case 9:
        return button({128, 164, 108, 30}, "Exit", Action::exit);
    case 10:
        return {{0, 0, 320, 196}, ink, {0, 0, ink, 0, 0, 0, 0}, {}};
    case 11:
        return {{24, 36, 272, 124}, 0xffff, lettering(ink), {}};
    case 12:
        return {{38, 46, 244, 24}, 0xffff, lettering(ink, true), "UI Playground"};
    case 13:
        return {{38, 76, 244, 36}, 0xffff, lettering(muted, true), "Choices, overlay, and toast."};
    default:
        return button({174, 120, 108, 30}, "Close", Action::close);
    }
}
void build(void*, MainScreenHandle view) {
    if (view.session != screen.session)
        return;
    auto n = node(built);
    if (help && built < 10) {
        n.color = dimmed(n.color);
        n.style.foreground = dimmed(n.style.foreground);
        n.style.border = dimmed(n.style.border);
        n.style.pressed = n.color;
    }
    auto widget =
        view.styledBox({}, n.bounds, n.color, n.style, n.label, n.action != Action::none || built == 10);
    if (widget.isErr())
        return;
    actions[widget.value().id] = n.action;
    if (++built < (help ? 15u : 10u))
        view.schedule(1);
}
void tapped(void*, MainScreenHandle, WidgetHandle);
Status paint() {
    auto opened = context->ui.miniApps.openWidgets(app, {.onTap = tapped, .onTimeout = build});
    if (opened.isErr())
        return Status::err(opened.error());
    screen = opened.value();
    built = 0;
    return screen.schedule(1);
}
void tapped(void*, MainScreenHandle view, WidgetHandle widget) {
    if (!context || screen.session != view.session || widget.id > built)
        return;
    const auto action = actions[widget.id];
    if (help) {
        if (action != Action::close)
            return;
        help = false;
    } else if (action == Action::about) {
        help = true;
    } else if (action == Action::exit) {
        context->ui.miniApps.close();
        return;
    } else if (action >= Action::ocean && action <= Action::sunset) {
        selected = unsigned(action) - unsigned(Action::ocean);
        notice = true;
        context->ui.miniApps.scheduleFrame(app, 1400);
    } else {
        return;
    }
    paint();
}
Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({app, "sample.ui-playground", "UI Playground", 1, 0});
}
Status create(StackchanContext& ctx, uint16_t id) {
    if (id != app)
        return Status::err(SC_INVALID);
    context = &ctx;
    selected = 0;
    notice = help = false;
    return paint();
}
Status dispose(StackchanContext&, uint16_t) {
    context = nullptr;
    screen = {};
    return Status::ok({});
}
Status elapsed(StackchanContext&, uint16_t id) {
    if (id != app || !context || !notice)
        return Status::ok({});
    notice = false;
    return paint();
}
constexpr Mod mod{.onContextCreated = setup,
                  .onMiniAppCreate = create,
                  .onMiniAppDispose = dispose,
                  .onMiniAppFrame = elapsed};
} // namespace
STACKCHAN_MOD(mod)
