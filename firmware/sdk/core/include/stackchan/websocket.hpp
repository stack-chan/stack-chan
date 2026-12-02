#pragma once
#include "mod.hpp"
#include "stackchan/websocket_abi.h"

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
inline Status openWorker(Text url, Text headers = {}, uint32_t pcm = 0) {
    struct Packet {
        sc_ws_worker_open h;
        char text[SC_WS_URL_LIMIT + SC_WS_WORKER_HEADER_LIMIT];
    } packet;
    if (!url.data || !url.size || url.size > SC_WS_URL_LIMIT || headers.size > SC_WS_WORKER_HEADER_LIMIT ||
        (headers.size && !headers.data))
        return Status::err(SC_INVALID);
    packet.h = {url.size | pcm, headers.size};
    detail::copy(packet.text, url.data, url.size);
    if (headers.size)
        detail::copy(packet.text + url.size, headers.data, headers.size);
    return detail::call(SC_WS_WORKER_OPEN, &packet, sizeof(packet.h) + url.size + headers.size);
}
template <size_t N> struct WorkerEvent {
    static_assert(N && N <= SC_WS_MESSAGE_LIMIT);
    sc_ws_worker_event header{};
    uint8_t bytes[N]{};
    Status next() { return detail::call(SC_WS_WORKER_NEXT, this, sizeof(header) + N); }
};
inline Status sendBinary(Bytes payload) {
    if (payload.size > SC_WS_MESSAGE_LIMIT || (payload.size && !payload.data))
        return Status::err(SC_INVALID);
    return detail::call(SC_WS_SEND_BINARY, const_cast<uint8_t*>(payload.data), payload.size);
}
inline Status close() {
    return detail::call(SC_WS_CLOSE);
}
} // namespace stackchan::websocket
