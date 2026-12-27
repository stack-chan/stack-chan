#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

bool active;

void observe(const InputEvent& event) {
    detail::write(SC_INPUT_TEST_DELIVERED, event);
}

Status start(StackchanContext& ctx) {
    auto& input = ctx.input;
    auto status = input.touchPanel.onEvent(observe);
    if (status.isOk())
        status = input.imu.onEvent(observe);
    if (status.isOk())
        status = input.touchPanel.start();
    if (status.isOk())
        status = input.imu.start();
    if (status.isOk())
        status = detail::write(SC_INPUT_TEST_CAPTURE, uint32_t{1});
    active = status.isOk();
    return active ? ctx.lifecycle.schedule(60000) : status;
}

Status close(StackchanContext& ctx) {
    if (!active)
        return Status::ok({});
    active = false;
    auto status = detail::write(SC_INPUT_TEST_CAPTURE, uint32_t{0});
    ctx.input.touchPanel.close();
    ctx.input.imu.close();
    return status;
}

constexpr Mod mod{nullptr, start, nullptr, close, nullptr, close};
} // namespace
STACKCHAN_MOD(mod)
