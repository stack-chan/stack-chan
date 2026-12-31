#pragma once
#include "stackchan/mod.hpp"

namespace stackchan {
struct QrPayload {
    Text complete;
    static constexpr unsigned maxBytes = SC_QR_MAX_BYTES;
};

// Present a dedicated MainScreen with optional caption commands. The QR owns
// the sprite atlas. Keep manual entry text in the caption, outside the box.
template<size_t N>
Status showQr(MainScreenHandle screen, QrPayload payload, MainCanvas<N>& frame,
              WidgetRect box = {72, 0, 176, 176}) {
    auto fail = [&](sc_status reason) {
        auto status = screen.setText("QR unavailable");
        return status.isErr() ? status : Status::err(reason);
    };
    const Text text = payload.complete;
    if (!text.data || !text.size || box.x < 0 || box.y < 0 ||
        box.x + box.width > MiniApps::width || box.y + box.height > MiniApps::height)
        return fail(SC_INVALID);
    auto& canvas = frame.canvas;
    const auto count = canvas.header.count;
    if (text.size > QrPayload::maxBytes || count + 5u > N) return fail(SC_LIMIT);
    if (box.width < 160 || box.height < 160) return fail(SC_LIMIT);

    auto clear = screen.setText({});
    if (clear.isErr()) return clear;
    struct {
        uint32_t session;
        char bytes[SC_QR_MAX_BYTES];
    } packet;
    packet.session = screen.session;
    detail::copy(packet.bytes, text.data, text.size);
    auto upload = detail::call(SC_MAIN_QR, &packet, sizeof(packet.session) + text.size);
    if (upload.isErr()) return fail(upload.error());
    canvas.rect(box.x, box.y, box.width, box.height, 0xffff);
    const int left = box.x + (box.width - 128) / 2, top = box.y + (box.height - 128) / 2;
    for (int slot = 0; slot < 4; ++slot)
        canvas.sprite(slot, left + slot % 2 * 64, top + slot / 2 * 64, 64, 64);
    auto result = screen.present(frame);
    canvas.header.count = count;
    return result.isErr() ? fail(result.error()) : result;
}
}
