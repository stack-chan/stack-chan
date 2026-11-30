#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
TimelineHandle movement{};
MainScreenHandle current{};
enum Node : uint8_t { marker, moveButton, moveLabel, backButton, backLabel };
struct Item {
    uint16_t kind;
    Node parent;
    WidgetRect rect;
    Text text;
};
constexpr Item layout[]{
    {SC_WIDGET_CONTAINER, marker, {20, 52, 44, 44}, {}},
    {SC_WIDGET_BUTTON, moveButton, {24, 124, 272, 44}, {}},
    {SC_WIDGET_TEXT, moveButton, {0, 0, 272, 44}, "Move"},
    {SC_WIDGET_BUTTON, backButton, {24, 4, 272, 36}, {}},
    {SC_WIDGET_TEXT, backButton, {0, 0, 272, 36}, "Back"},
};
WidgetHandle nodes[sizeof(layout) / sizeof(layout[0])]{};
unsigned stage{};
bool forward{};

void closed(void*) {
    current = {};
    movement = {};
    forward = false;
    stage = 0;
}

void tapped(void*, MainScreenHandle screen, WidgetHandle target) {
    if (target.session != current.session)
        return;
    if (target.id == nodes[backButton].id) {
        screen.close();
    } else if (target.id == nodes[moveButton].id && movement.id) {
        const int destination = forward ? 20 : 252;
        if (movement.to(destination, 180, TimelineCurve::quadEaseOut).isOk())
            forward = !forward;
    }
}

void build(void*, MainScreenHandle screen) {
    if (stage == 0) {
        for (unsigned i = 0; i < sizeof(layout) / sizeof(layout[0]); ++i) {
            const auto& item = layout[i];
            auto node = item.kind == SC_WIDGET_CONTAINER ? screen.container({}, item.rect, 0x07ff)
                        : item.kind == SC_WIDGET_BUTTON
                            ? screen.button({}, item.rect)
                            : screen.label(nodes[item.parent], item.rect, item.text);
            if (node.isErr()) {
                screen.close();
                return;
            }
            nodes[i] = node.value();
        }
    } else if (stage == 1) {
        auto result = screen.createTimeline(20);
        if (result.isErr()) {
            screen.close();
            return;
        }
        movement = result.value();
    } else {
        if (movement.bindX(nodes[marker]).isErr())
            screen.close();
        return;
    }
    ++stage;
    screen.schedule(1);
}

Status open(StackchanContext& ctx, uint16_t) {
    if (current.session)
        return Status::ok({});
    auto status = ctx.ui.closeDrawer();
    if (status.isErr())
        return status;
    MainScreen hooks{};
    hooks.onClose = closed;
    hooks.onTimeout = build;
    hooks.onTap = tapped;
    auto result = ctx.ui.setMain(hooks);
    if (result.isErr())
        return Status::err(result.error());
    current = result.value();
    return current.schedule(1);
}

Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "timeline-motion", "Timeline motion", ""});
}

Status stop(StackchanContext& ctx) {
    if (current.session)
        current.close();
    return ctx.ui.removeDrawerButton("timeline-motion");
}

Status openDrawer(StackchanContext& ctx) {
    return ctx.ui.openDrawer();
}
constexpr Mod mod{nullptr, start, openDrawer, stop, open};
} // namespace
STACKCHAN_MOD(mod)
