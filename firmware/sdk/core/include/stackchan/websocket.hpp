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
struct WorkerOpenPacket {
    sc_ws_worker_open header;
    char text[SC_WS_URL_LIMIT + SC_WS_WORKER_HEADER_LIMIT];

    uint32_t fill(Text url, Text headers, uint32_t pcm) {
        if (!url.data || !url.size || url.size > SC_WS_URL_LIMIT ||
            headers.size > SC_WS_WORKER_HEADER_LIMIT || (headers.size && !headers.data))
            return 0;
        header = {url.size | pcm, headers.size};
        detail::copy(text, url.data, url.size);
        detail::copy(text + url.size, headers.data, headers.size);
        return sizeof(header) + url.size + headers.size;
    }
};
inline Status openWorker(Text url, Text headers = {}, uint32_t pcm = 0) {
    WorkerOpenPacket packet;
    auto size = packet.fill(url, headers, pcm);
    return size ? detail::call(SC_WS_WORKER_OPEN, &packet, size) : Status::err(SC_INVALID);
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

struct Connection {
    uint32_t id{};

    Status open(Text url, Text headers = {}) {
        if (id)
            return Status::err(SC_BUSY);
        struct {
            sc_ws_connection_call call;
            WorkerOpenPacket request;
        } packet;
        packet.call = {0, SC_WS_WORKER_OPEN};
        auto size = packet.request.fill(url, headers, 0);
        if (!size)
            return Status::err(SC_INVALID);
        auto status = detail::call(SC_WS_CONNECTION_CALL, &packet, sizeof(packet.call) + size);
        if (status.isOk())
            id = packet.call.id;
        return status;
    }

    Status close() {
        sc_ws_connection_call call{id, SC_WS_CLOSE};
        auto status = detail::call(SC_WS_CONNECTION_CALL, &call, sizeof(call));
        if (status.isOk() || status.error() == SC_UNAVAILABLE)
            id = 0;
        return status;
    }
};

template <size_t N> struct ConnectionEvent {
    static_assert(N && N <= SC_WS_MESSAGE_LIMIT);
    sc_ws_connection_call call{};
    sc_ws_worker_event header{};
    uint8_t bytes[N]{};

    Status next(Connection connection) {
        call = {connection.id, SC_WS_WORKER_NEXT};
        return detail::call(SC_WS_CONNECTION_CALL, this, sizeof(call) + sizeof(header) + N);
    }
};

template <size_t N> struct ConnectionPayload {
    static_assert(N && N <= SC_WS_MESSAGE_LIMIT);
    sc_ws_connection_call call{};
    uint8_t bytes[N]{};

    Status sendText(Connection connection, uint32_t length) {
        return send(connection, SC_WS_SEND_TEXT, length);
    }
    Status sendBinary(Connection connection, uint32_t length) {
        return send(connection, SC_WS_SEND_BINARY, length);
    }

  private:
    Status send(Connection connection, uint32_t operation, uint32_t length) {
        if (length > N)
            return Status::err(SC_INVALID);
        call = {connection.id, operation};
        return detail::call(SC_WS_CONNECTION_CALL, this, sizeof(call) + length);
    }
};
} // namespace stackchan::websocket
