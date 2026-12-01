#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr Translation catalog[]{{"localizedDrawer.label", {"言語", "Language", "语言"}}};

Status setup(StackchanContext& ctx) {
    ctx.i18n.useCatalog(catalog);
    MessageBuffer<sizeof(DrawerButton::label)> message;
    auto label = ctx.i18n.localize("localizedDrawer.label", message);
    if (label.isErr())
        return Status::err(label.error());
    DrawerButton button{1, "localized-drawer:language", "", ""};
    detail::copy(button.label, label.value().data, label.value().size);
    return ctx.ui.addDrawerButton(button);
}

Status action(StackchanContext& ctx, uint16_t id) {
    return id == 1 ? ctx.ui.closeDrawer() : Status::ok({});
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, action};
} // namespace
STACKCHAN_MOD(mod)
