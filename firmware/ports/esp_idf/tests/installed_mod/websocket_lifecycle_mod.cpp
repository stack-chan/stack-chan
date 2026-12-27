#include "stackchan/websocket.hpp"

using namespace stackchan;
namespace {
websocket::Connection control, playback;
Status openBoth(StackchanContext&) {
    const auto result = control.open("ws://fixture/control");
    return result.isOk() ? playback.open("ws://fixture/playback") : result;
}
Status failOnTouch(StackchanContext&) {
    return Status::err(SC_IO);
}
constexpr Mod mod{nullptr, openBoth, failOnTouch, nullptr};
} // namespace
STACKCHAN_MOD(mod)
