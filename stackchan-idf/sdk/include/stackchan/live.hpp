#pragma once
#include "live_abi.h"
#include "mod.hpp"

namespace stackchan::live {
inline Result<sc_live_status> status() {
    return detail::read<sc_live_status>(SC_LIVE_STATUS);
}
inline Status open(const sc_live_options& options) {
    return detail::call(SC_LIVE_OPEN, const_cast<sc_live_options*>(&options), sizeof(options));
}
inline Status mute(bool value) {
    return detail::write(SC_LIVE_MUTE, uint32_t(value));
}
inline Status close() {
    return detail::call(SC_LIVE_CLOSE);
}
} // namespace stackchan::live
