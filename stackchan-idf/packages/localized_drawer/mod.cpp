#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
constexpr Translation catalog[]{{"localizedDrawer.label",{"言語","Language","语言"}}};
MessageBuffer<256> message;
Status setup(StackchanContext& ctx) {
    ctx.i18n.useCatalog(catalog);
    auto label=ctx.i18n.localize("localizedDrawer.label",message);
    if (label.isErr()) return Status::err(label.error());
    DrawerButton button{1,"localized-drawer:language","",""};
    detail::copy(button.label,label.value().data,label.value().size);
    auto result=ctx.ui.setDrawerButtons(&button,1);
    if (result.isErr()) return result;
    auto title=ctx.i18n.localize("settings.languageTitle",message);
    if (title.isErr()) return Status::err(title.error());
    MiniAppDefinition app{1,"localized-drawer","",1,0};
    detail::copy(app.title,title.value().data,title.value().size);
    return ctx.ui.miniApps.registerApp(app);
}
Status cycle(StackchanContext& ctx) {
    auto locale=ctx.i18n.locale();
    if (locale.isErr()) return Status::err(locale.error());
    constexpr Text codes[]{"ja","en","zh-CN"};
    auto result=ctx.i18n.setLocalizationLanguage(codes[(unsigned(locale.value())+1)%3]);
    if (result.isOk()) result=ctx.ui.miniApps.unregisterApp("localized-drawer");
    if (result.isOk()) result=setup(ctx);
    return result;
}
Status action(StackchanContext& ctx,uint16_t) { return ctx.ui.closeDrawer(); }
Status appView(StackchanContext& ctx,uint16_t handle) {
    const LocalizationValue values[]{{"percent",37.5}};
    auto t=ctx.i18n.localize("settings.volumeValue",message,values,1);
    if (t.isErr()) return Status::err(t.error());
    MiniAppView view{handle};
    detail::copy(view.text,t.value().data,t.value().size);
    return ctx.ui.miniApps.setView(view);
}
constexpr Mod mod{nullptr,setup,cycle,nullptr,action,nullptr,appView};
}
STACKCHAN_MOD(mod)
