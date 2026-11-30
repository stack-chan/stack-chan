#pragma once
#include "mod.hpp"

namespace stackchan {
namespace detail {
struct BalloonPacket {
    sc_balloon_header header;
    char text[SC_BALLOON_MAX_TEXT];
};
inline BalloonPacket packet{};

inline Status sendBalloon(const Text* lines, uint32_t count, bool fixedRows, ShowBalloonOptions opts) {
    if (!lines || count == 0 || count > SC_BALLOON_MAX_ROWS) return Status::err(SC_INVALID);
    // MOD events are serialized; reuse the packet so text updates do not consume the guest stack.
    packet.header = {{opts.left, opts.right, opts.top, opts.bottom, opts.width, opts.height,
                      static_cast<uint8_t>(opts.tail), 0}, static_cast<uint16_t>(fixedRows ? count : 0), {}};
    uint32_t used = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (lines[i].size > SC_BALLOON_MAX_TEXT - used) return Status::err(SC_LIMIT);
        if (lines[i].size && !lines[i].data) return Status::err(SC_INVALID);
        if (fixedRows) packet.header.row_bytes[i] = static_cast<uint16_t>(lines[i].size);
        detail::copy(packet.text + used, lines[i].data, lines[i].size);
        used += lines[i].size;
    }
    return detail::call(SC_BALLOON_SHOW, &packet, sizeof(packet.header) + used);
}
}
inline Status UI::showBalloon(Text text, ShowBalloonOptions options) const {
    if (text.size > SC_BALLOON_MAX_TEXT)
        return Status::err(SC_LIMIT);
    if (text.size && !text.data)
        return Status::err(SC_INVALID);
    auto& packet = detail::packet;
    packet.header.rows = 0;
    packet.header.options = {options.left,
                             options.right,
                             options.top,
                             options.bottom,
                             options.width,
                             options.height,
                             static_cast<uint8_t>(options.tail),
                             0};
    detail::copy(packet.text, text.data, text.size);
    return detail::call(SC_BALLOON_SHOW, &packet, sizeof(packet.header) + text.size);
}
inline Status UI::showBalloonLines(const Text* lines, uint32_t count, ShowBalloonOptions options) const {
    return detail::sendBalloon(lines, count, true, options);
}
}
