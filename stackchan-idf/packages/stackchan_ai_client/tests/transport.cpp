#include "../transport.hpp"

namespace hub {
using namespace stackchan;

// Only the PC fixture implements this second worker namespace.
constexpr uint32_t secondWorker = 1000;

Status openWorker(Lane lane, Text url) {
    if (lane == Lane::control)
        return websocket::openWorker(url);
    struct {
        sc_ws_worker_open header;
        char url[SC_WS_URL_LIMIT];
    } packet{{url.size, 0}, {}};
    if (url.size > sizeof(packet.url))
        return Status::err(SC_LIMIT);
    detail::copy(packet.url, url.data, url.size);
    return detail::call(secondWorker + SC_WS_WORKER_OPEN, &packet, sizeof(packet.header) + url.size);
}
Status next(Lane lane, Event& event) {
    return lane == Lane::control ? event.next()
                                 : detail::call(secondWorker + SC_WS_WORKER_NEXT, &event,
                                                sizeof(event.header) + sizeof(event.bytes));
}
Status send(Lane lane, Text text) {
    return lane == Lane::control ? websocket::send(text) : detail::text(secondWorker + SC_WS_SEND_TEXT, text);
}
Status close(Lane lane) {
    return lane == Lane::control ? websocket::close() : detail::call(secondWorker + SC_WS_CLOSE);
}
} // namespace hub
