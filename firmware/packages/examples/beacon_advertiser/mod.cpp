#include "../beacon_scanner/greetings.hpp"
namespace {
using namespace stackchan;
StackchanContext* robot{};
sc_beacon packet = greetings::packet;
constexpr DrawerButton actions[]{{1, "beacon-hello", "Hello", ""}, {2, "beacon-bye", "Bye", ""}};
constexpr Text keys[]{"beacon-hello", "beacon-bye"};
unsigned buttons{}, drawerItems{};
Status announce(unsigned command, uint32_t ticks) {
    if (!robot)
        return Status::err(SC_UNAVAILABLE);
    auto text = greetings::phrase(command, ticks ^ packet.major);
    auto spoken = robot->audio.say(text);
    if (spoken.isErr())
        return spoken;
    ++packet.major;
    packet.minor = command;
    return robot->connectivity.beacon.advertise(packet);
}
void pressed(const InputEvent& e) {
    if (e.pressed)
        announce(e.code == SC_BUTTON_A ? 1 : 2, e.ticks);
}
Status drawer(StackchanContext& ctx, uint16_t command) {
    if (command != 1 && command != 2)
        return Status::err(SC_INVALID);
    ctx.ui.closeDrawer();
    return announce(command, packet.major + 1);
}
Status close(StackchanContext& ctx) {
    robot = nullptr;
    auto result = ctx.connectivity.beacon.close();
    ButtonInput* channels[]{&ctx.input.button.a, &ctx.input.button.b};
    for (unsigned i = 0; i < 2; ++i) {
        if (!((buttons | drawerItems) & (1u << i)))
            continue;
        auto status =
            buttons & (1u << i) ? channels[i]->onEvent(nullptr) : ctx.ui.removeDrawerButton(keys[i]);
        if (status.isErr())
            result = status;
    }
    buttons = drawerItems = 0;
    return result;
}
Status start(StackchanContext& ctx) {
    ButtonInput* channels[]{&ctx.input.button.a, &ctx.input.button.b};
    for (unsigned i = 0; i < 2; ++i) {
        auto available = channels[i]->available();
        if (available.isErr() && available.error() != SC_UNAVAILABLE) {
            close(ctx);
            return Status::err(available.error());
        }
        bool physical = available.isOk() && available.value();
        auto status = physical ? channels[i]->onEvent(pressed) : ctx.ui.addDrawerButton(actions[i]);
        if (status.isErr()) {
            close(ctx);
            return status;
        }
        (physical ? buttons : drawerItems) |= 1u << i;
    }
    robot = &ctx;
    return Status::ok({});
}
constexpr Mod mod{nullptr, start, nullptr, close, drawer};
} // namespace
STACKCHAN_MOD(mod)
