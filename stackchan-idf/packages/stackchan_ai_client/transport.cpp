#include "transport.hpp"

namespace hub {
namespace {
Lane owner;
bool active{};
bool owns(Lane lane) {
    return active && owner == lane;
}
} // namespace

Status openWorker(Lane lane, Text url) {
    if (owns(lane))
        return Status::err(SC_BUSY);
    auto result = stackchan::websocket::openWorker(url);
    if (result.isOk()) {
        owner = lane;
        active = true;
    }
    return result;
}
Status next(Lane lane, Event& event) {
    return owns(lane) ? event.next() : Status::err(SC_UNAVAILABLE);
}
Status send(Lane lane, Text text) {
    return owns(lane) ? stackchan::websocket::send(text) : Status::err(SC_UNAVAILABLE);
}
Status close(Lane lane) {
    if (!owns(lane))
        return Status::ok({});
    auto result = stackchan::websocket::close();
    if (result.isOk())
        active = false;
    return result;
}
} // namespace hub
