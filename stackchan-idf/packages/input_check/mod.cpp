#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t app = 1;
unsigned stage;
sc_input_counts before{};
void observe(const InputEvent&) {}

Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({app, "input-check", "Input check", 1, 0});
}
Status create(StackchanContext& ctx, uint16_t) {
    stage = 0;
    return ctx.ui.miniApps.scheduleFrame(app, 40);
}
Status cleanup(StackchanContext& ctx, uint16_t) {
    ctx.input.button.power.onEvent(nullptr);
    ctx.input.touchPanel.close();
    return ctx.input.imu.close();
}
Status advance(StackchanContext& ctx, uint16_t) {
    auto& input = ctx.input;
    auto counts = detail::read<sc_input_counts>(SC_INPUT_TEST_COUNTS);
    bool ok = counts.isOk();
    if (stage == 0) {
        TouchPanelInput::Options invalid{}, twelve{};
        invalid.channels = 13;
        twelve.channels = 12;
        ok = ok && input.button.power.available().value() && !input.button.a.available().value() &&
             !input.button.b.available().value() && !input.button.c.available().value() &&
             input.imu.available().value() && input.touchPanel.available().value() &&
             input.touchPanel.configure(invalid).error() == SC_INVALID &&
             input.touchPanel.configure(twelve).isOk() && input.touchPanel.start().isOk() &&
             input.touchPanel.subscribe(observe).isOk() && input.button.power.onEvent(observe).isOk() &&
             input.imu.onEvent(observe).isOk() && input.imu.start().isOk();
    } else if (stage == 1 || stage == 3) {
        auto sample = input.touchPanel.sample();
        ok = ok && counts.value().buttons > before.buttons && counts.value().imu > before.imu &&
             counts.value().panel > before.panel && sample.isOk() && sample.value().count == (stage == 1 ? 12u : 3u);
        if (sample.isOk())
            for (unsigned i = 0; i < sample.value().count; ++i) ok = ok && sample.value().channels[i] <= 3;
        ok = ok && input.touchPanel.stop().isOk() && input.imu.stop().isOk();
        counts = detail::read<sc_input_counts>(SC_INPUT_TEST_COUNTS);
    } else {
        TouchPanelInput::Options three{};
        three.channels = 3;
        ok = ok && counts.value().imu == before.imu && counts.value().panel == before.panel &&
             input.touchPanel.configure(three).isOk() && input.touchPanel.start().isOk() && input.imu.start().isOk();
    }
    before = counts.value();
    if (!ok) {
        MiniAppView fail{app, "Input check failed at 0", {}};
        fail.text[22] = char('0' + stage);
        return ctx.ui.miniApps.setView(fail);
    }
    if (++stage == 4)
        return ctx.ui.miniApps.setView({app,"Power Si12T BMI270 stop restart OK",{}});
    return ctx.ui.miniApps.scheduleFrame(app, 600);
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, cleanup, nullptr, advance};
}
STACKCHAN_MOD(mod)
