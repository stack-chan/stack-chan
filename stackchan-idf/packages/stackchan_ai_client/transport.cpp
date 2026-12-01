#include "transport.hpp"

namespace hub {
namespace {
stackchan::websocket::Connection control, ensemble;
stackchan::websocket::Connection& connection(Lane lane) {
    return lane == Lane::control ? control : ensemble;
}
} // namespace

Status openWorker(Lane lane, Text url) {
    return connection(lane).open(url);
}
Status next(Lane lane, Event& event) {
    return event.next(connection(lane));
}
Status send(Lane lane, Text text) {
    static stackchan::websocket::ConnectionPayload<4096> payload;
    if (text.size > sizeof(payload.bytes))
        return Status::err(SC_LIMIT);
    stackchan::detail::copy(payload.bytes, text.data, text.size);
    return payload.sendText(connection(lane), text.size);
}
Status close(Lane lane) {
    return connection(lane).close();
}
} // namespace hub
