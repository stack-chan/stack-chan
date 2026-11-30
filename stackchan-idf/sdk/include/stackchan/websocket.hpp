#pragma once
#include "mod.hpp"
#include "websocket_abi.h"

namespace stackchan::websocket {
inline Status open(Text url) {
    return url.data && url.size && url.size <= SC_WS_URL_LIMIT ? detail::text(SC_WS_OPEN, url)
                                                               : Status::err(SC_INVALID);
}
inline Status openMessages(Text url) {
    return url.data && url.size && url.size <= SC_WS_URL_LIMIT ? detail::text(SC_WS_OPEN_MESSAGES, url)
                                                               : Status::err(SC_INVALID);
}
template <size_t N> struct Message {
    static_assert(N > 0 && N <= SC_WS_MESSAGE_LIMIT);
    sc_ws_message header{};
    char text[N]{};
    Status read() { return detail::call(SC_WS_READ_MESSAGE, this, sizeof(header) + N); }
};
inline Status latest(sc_ws_message& cursor) {
    return detail::call(SC_WS_READ_MESSAGE, &cursor, sizeof(cursor));
}
inline Status send(Text text) {
    return (!text.size || text.data) && text.size <= SC_WS_MESSAGE_LIMIT ? detail::text(SC_WS_SEND_TEXT, text)
                                                                         : Status::err(SC_INVALID);
}
inline Status snapshot(sc_ws_snapshot& state) {
    return detail::call(SC_WS_SNAPSHOT, &state, sizeof(state));
}
inline Status close() {
    return detail::call(SC_WS_CLOSE);
}
} // namespace stackchan::websocket
