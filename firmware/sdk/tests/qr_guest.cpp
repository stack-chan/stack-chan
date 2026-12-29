#include "stackchan/qr.hpp"
#include "payloads.hpp"

using namespace stackchan;
static MainScreenHandle screen;
static MainCanvas<16> frame;
static unsigned step;

Status start(StackchanContext& ctx) {
    auto result = UI{}.setMain({});
    if (result.isErr()) return Status::err(result.error());
    screen = result.value();
    frame.canvas.clear(1, 0x0000);
    auto label = frame.canvas.label(126, 180, "ABCD-EFGH", 0xffff);
    return label.isErr() ? label : ctx.lifecycle.schedule(1);
}

Status update(StackchanContext& ctx) {
    if (ctx.lifecycle.schedule(1).isErr()) return Status::err(SC_IO);
    if (step < sizeof(payloads) / sizeof(*payloads))
        return showQr(screen, {payloads[step++]}, frame);
    static const char longText[QrPayload::maxBytes + 1]{};
    MainCanvas<4> shortFrame{};
    Status status = Status::err(SC_INVALID);
    switch (step++ - sizeof(payloads) / sizeof(*payloads)) {
        case 0: status = showQr(screen, {}, frame); break;
        case 1: status = showQr(screen, {{longText, sizeof(longText)}}, frame); break;
        case 2: status = showQr(screen, {"too small"}, frame, {0, 0, 100, 100}); break;
        case 3: status = showQr(screen, {"clipped"}, frame, {180, 0, 176, 176}); break;
        case 4: status = showQr(screen, {"no space"}, shortFrame); break;
        case 5: status = showQr(screen, {"upload failed"}, frame); break;
        case 6: return showQr(screen, {"retry"}, frame);
        default: return screen.close();
    }
    return status.isErr() ? Status::ok({}) : Status::err(SC_INVALID);
}

constexpr Mod fixture() {
    Mod mod{nullptr, start};
    mod.onTimer = update;
    return mod;
}
STACKCHAN_MOD(fixture())
