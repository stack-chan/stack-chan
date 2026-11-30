#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

constexpr uint16_t openAction = 1;
constexpr Text drawerKey{"drawer-screen"};
enum Node : uint8_t { background, back, backLabel, message, showMessage, showLabel };
enum class Kind : uint8_t { container, button, label };
struct NodeSpec {
    Kind kind;
    Node parent;
    WidgetRect bounds;
    Text text;
};
constexpr NodeSpec layout[]{
    {Kind::container, background, {0, 0, 320, 196}, {}},
    {Kind::button, background, {24, 4, 272, 44}, {}},
    {Kind::label, back, {0, 0, 272, 44}, "Back"},
    {Kind::label, background, {0, 74, 320, 40}, "Ready"},
    {Kind::button, background, {24, 124, 272, 44}, {}},
    {Kind::label, showMessage, {0, 0, 272, 44}, "Show message"},
};

bool built{};
MainScreenHandle current{};
WidgetHandle nodes[sizeof(layout) / sizeof(layout[0])]{};

void closed(void*) {
    built = false;
    current = {};
    for (auto& node : nodes)
        node = {};
}

void tapped(void*, MainScreenHandle screen, WidgetHandle target) {
    if (!current.session || screen.session != current.session || target.session != current.session)
        return;
    if (target.id == nodes[back].id) {
        screen.close();
    } else if (target.id == nodes[showMessage].id) {
        if (screen.setLabel(nodes[message], "Hello!").isOk())
            screen.schedule(1500);
    }
}

Result<WidgetHandle> createNode(MainScreenHandle screen, WidgetHandle parent, const NodeSpec& spec) {
    switch (spec.kind) {
    case Kind::container:
        return screen.container(parent, spec.bounds, 0xffff);
    case Kind::button:
        return screen.button(parent, spec.bounds, 0xdefb);
    case Kind::label:
        return screen.label(parent, spec.bounds, spec.text, 0x1082);
    }
    return Result<WidgetHandle>::err(SC_INVALID);
}

void timeout(void*, MainScreenHandle screen) {
    if (screen.session != current.session)
        return;
    if (built) {
        screen.setLabel(nodes[message], "Ready");
        return;
    }
    for (unsigned i = 0; i < sizeof(layout) / sizeof(layout[0]); ++i) {
        const auto& spec = layout[i];
        auto result = createNode(screen, nodes[spec.parent], spec);
        if (result.isErr()) {
            screen.close();
            return;
        }
        nodes[i] = result.value();
    }
    built = true;
}

Status open(StackchanContext& ctx, uint16_t action) {
    if (action != openAction)
        return Status::err(SC_INVALID);
    if (current.session)
        return Status::ok({});
    auto dismissed = ctx.ui.closeDrawer();
    if (dismissed.isErr())
        return dismissed;
    MainScreen hooks{};
    hooks.onClose = closed;
    hooks.onTap = tapped;
    hooks.onTimeout = timeout;
    auto opened = ctx.ui.setMain(hooks);
    if (opened.isErr())
        return Status::err(opened.error());
    current = opened.value();
    return current.schedule(1);
}

Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({openAction, "drawer-screen", "Message screen", ""});
}

Status stop(StackchanContext& ctx) {
    if (current.session)
        current.close();
    return ctx.ui.removeDrawerButton(drawerKey);
}

constexpr Mod mod{nullptr, start, nullptr, stop, open};
} // namespace
STACKCHAN_MOD(mod)
