#pragma once
#include "live_abi.h"
#include "mod.hpp"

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
inline Status mute(bool value) {
    return detail::write(SC_LIVE_MUTE, uint32_t(value));
}
inline Status close() {
    return detail::call(SC_LIVE_CLOSE);
}
} // namespace stackchan::live
