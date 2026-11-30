#pragma once
#include "stackchan/balloon_model.hpp"
#include <cstring>
#include <string_view>

namespace stackchan::usb {
inline bool showCaptionBalloon(expression::BalloonModel& balloon, std::string_view text) {
    struct {
        sc_balloon_header header;
        char text[35 * 4 * 2 + 1];
    } packet{};
    if (text.size() > sizeof(packet.text))
        return false;
    packet.header.options = {0, 0, SC_BALLOON_AUTO, 4, SC_BALLOON_AUTO, 44, SC_BALLOON_AUTO_TAIL, 0};
    std::memcpy(packet.text, text.data(), text.size());
    return balloon.show(&packet, sizeof(packet.header) + text.size());
}
} // namespace stackchan::usb
