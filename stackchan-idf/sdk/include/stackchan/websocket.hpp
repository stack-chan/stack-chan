#pragma once
#include "mod.hpp"
#include "websocket_abi.h"

namespace stackchan::websocket {
inline Status open(Text url) {
    return url.data && url.size && url.size <= SC_WS_URL_LIMIT ? detail::text(SC_WS_OPEN, url)
                                                               : Status::err(SC_INVALID);
}
inline Status snapshot(sc_ws_snapshot& state) {
    return detail::call(SC_WS_SNAPSHOT, &state, sizeof(state));
}
inline Status close() {
    return detail::call(SC_WS_CLOSE);
}
} // namespace stackchan::websocket
