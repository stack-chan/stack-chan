#pragma once
#include "stackchan/balloon_model.hpp"
#include <string_view>

namespace stackchan::usb {
inline bool showCaptionBalloon(expression::BalloonModel& balloon, std::string_view text) {
    struct {
        sc_balloon_header header;
        char text[35 * 4 * 2 + 1];
    } packet{};
    text = text.substr(0, text.find('\0'));
    if (text.size() > sizeof(packet.text))
        return false;
    packet.header.options = {0, 0, SC_BALLOON_AUTO, 4, SC_BALLOON_AUTO, 44, SC_BALLOON_AUTO_TAIL, 0};
    for (size_t i = 0; i < text.size(); ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        packet.text[i] = ((byte < 32 && byte != '\n') || byte == 127) ? '?' : text[i];
    }
    return balloon.show(&packet, sizeof(packet.header) + text.size());
}
} // namespace stackchan::usb
