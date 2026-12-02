#include "../../../packages/examples/stackchan_jump/jump.hpp"

namespace {
using namespace stackchan;
Status setup(StackchanContext& ctx) {
    auto status = ctx.face.setColor(Theme::secondary, 255, 255, 255);
    if (status.isErr())
        return status;
    const MiniAppDefinition apps[]{
        {1, "test.camera", "A5あ日设东 Camera", SC_MINI_ICON_CAMERA, 0},
        {2, "test.clock", "B Clock", SC_MINI_ICON_CLOCK, 0},
        {3, "test.play", "C Play", SC_MINI_ICON_DEFAULT, 0},
        {4, "test.volume", "D Volume", SC_MINI_ICON_VOLUME, 0},
        {5, "test.wifi", "E Wi-Fi", SC_MINI_ICON_WIFI, 0},
    };
    for (const auto& app : apps) {
        status = ctx.ui.miniApps.registerApp(app);
        if (status.isErr())
            return status;
    }
    return jump::setup(ctx);
}
constexpr Mod mod{nullptr,      setup,         nullptr, nullptr,     nullptr,    nullptr,
                  jump::create, jump::dispose, nullptr, jump::frame, jump::touch};
} // namespace
STACKCHAN_MOD(mod)
