#pragma once
#include "mod.hpp"
#include "stackchan/live_abi.h"

namespace stackchan::live {
inline Result<uint32_t> configured() {
    return detail::read<uint32_t>(SC_LIVE_CONFIGURED);
}
inline Result<sc_live_status> status() {
    return detail::read<sc_live_status>(SC_LIVE_STATUS);
}
inline Status open(const sc_live_options& options) {
    return detail::call(SC_LIVE_OPEN, const_cast<sc_live_options*>(&options), sizeof(options));
}
inline Status open(const sc_live_subscribed_options& options) {
    return detail::call(SC_LIVE_OPEN_SUBSCRIBED, const_cast<sc_live_subscribed_options*>(&options),
                        sizeof(options));
}
inline Status nextEvent(sc_live_event& event) {
    return detail::call(SC_LIVE_NEXT_EVENT, &event, sizeof(event));
}
inline Status open(const sc_live_route_options& options) {
    return detail::call(SC_LIVE_OPEN_ROUTED, const_cast<sc_live_route_options*>(&options), sizeof(options));
}
inline Status open(const sc_live_broker_options& options) {
    return detail::call(SC_LIVE_OPEN_BROKER, const_cast<sc_live_broker_options*>(&options), sizeof(options));
}
inline Status mute(bool value) {
    return detail::write(SC_LIVE_MUTE, uint32_t(value));
}
inline Status nextDelegation(sc_live_delegation_input& input) {
    return detail::call(SC_LIVE_DELEGATE, &input, sizeof(input));
}
inline Status finishDelegation(const sc_live_delegation_reply& reply) {
    return detail::call(SC_LIVE_DELEGATE, const_cast<sc_live_delegation_reply*>(&reply), sizeof(reply));
}
inline Status nextDelegation(sc_live_delegation_context& context) {
    return detail::call(SC_LIVE_DELEGATE, &context, sizeof(context));
}
inline Status close() {
    return detail::call(SC_LIVE_CLOSE);
}
} // namespace stackchan::live
