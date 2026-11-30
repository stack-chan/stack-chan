#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t handle = 0x55;
constexpr uint16_t color(uint32_t rgb) {
    return ((rgb >> 19) << 11) | (((rgb >> 10) & 63) << 5) | ((rgb >> 3) & 31);
}
constexpr uint16_t title = color(0x0f172a), body = color(0x475569), blue = color(0x2563eb),
                   line = color(0xcbd5e1), white = 0xffff;
constexpr Text choices[]{"Ocean", "Forest", "Sunset"};
enum Target { none, ocean, forest, sunset, about, exitApp, helpClose };
unsigned selected;
Target pressed;
bool help, notice, active;
MiniAppCanvas<128> canvas;
struct Button {
    Target target;
    int x, y;
    Text label;
    bool secondary;
};
constexpr Button buttons[] = {{about, 12, 164, "About", false},
                              {exitApp, 128, 164, "Exit", true},
                              {helpClose, 174, 120, "Close", true}};
void button(const Button &b) {
    auto fill = b.secondary ? (pressed == b.target ? line : color(0xe2e8f0))
                            : (pressed == b.target ? color(0x1d4ed8) : blue);
    canvas.rect(b.x, b.y, 108, 30, fill);
    canvas.label(b.x + 54 - int(b.label.size) * 4, b.y + 8, b.label, b.secondary ? title : white);
}
Status paint(StackchanContext &ctx) {
    canvas.clear(handle, color(0xf8fafc));
    canvas.label(12, 11, "UI Playground", title);
    if (notice) {
        canvas.rect(12, 30, 296, 28, color(0x0f172c));
        const auto choice = choices[selected];
        int x = 160 - int(choice.size + 9) * 4;
        canvas.label(x, 37, choice, white);
        canvas.label(x + int(choice.size + 1) * 8, 37, "selected", white);
    } else
        canvas.label(12, 37, "Choose a theme color", body);
    canvas.rect(12, 62, 296, 1, line);
    for (unsigned i = 0; i < 3; ++i) {
        int y = 68 + i * 30;
        int border = i == selected ? 2 : 1;
        canvas.rect(12, y, 296, 30, i == selected ? blue : line);
        canvas.rect(12 + border, y + border, 296 - border * 2, 30 - border * 2,
                    i == selected ? color(0xeff6ff) : white);
        if (i == selected)
            canvas.rect(20, y + 9, 12, 12, blue);
        canvas.label(40, y + 8, choices[i], title);
    }
    button(buttons[0]);
    button(buttons[1]);
    if (help) {
        canvas.rect(0, 0, 320, 196, title, 204);
        canvas.rect(24, 36, 272, 124, white);
        canvas.label(38, 51, "UI Playground", title);
        canvas.label(38, 87, "Choices, overlay, and toast.", body);
        button(buttons[2]);
    }
    return ctx.ui.miniApps.present(canvas);
}
Target hit(unsigned x, unsigned y) {
    for (auto &b : buttons) {
        if ((b.target == helpClose) != help)
            continue;
        if (x >= unsigned(b.x) && x < unsigned(b.x + 108) && y >= unsigned(b.y) && y < unsigned(b.y + 30))
            return b.target;
    }
    if (!help && x >= 12 && x < 308 && y >= 68 && y < 158)
        return Target(ocean + (y - 68) / 30);
    return none;
}
Status setup(StackchanContext &ctx) {
    return ctx.ui.miniApps.registerApp({handle, "sample.ui-playground", "UI Playground", 1, 0});
}
Status create(StackchanContext &ctx, uint16_t id) {
    if (id != handle)
        return Status::err(SC_INVALID);
    active = true;
    selected = 0;
    help = notice = false;
    pressed = none;
    return paint(ctx);
}
Status dispose(StackchanContext &, uint16_t id) {
    if (id == handle)
        active = false;
    return Status::ok({});
}
Status begin(StackchanContext &ctx, uint16_t x, uint16_t y) {
    if (!active)
        return Status::ok({});
    pressed = hit(x, y);
    return pressed >= about ? paint(ctx) : Status::ok({});
}
Status end(StackchanContext &ctx, uint16_t x, uint16_t y) {
    if (!active)
        return Status::ok({});
    auto target = hit(x, y);
    auto began = pressed;
    pressed = none;
    if (target == none || target != began)
        return began >= about ? paint(ctx) : Status::ok({});
    if (target == exitApp)
        return ctx.ui.miniApps.close();
    if (target == about || target == helpClose) {
        help = target == about;
        return paint(ctx);
    }
    selected = unsigned(target - ocean);
    notice = true;
    auto result = paint(ctx);
    return result.isErr() ? result : ctx.ui.miniApps.scheduleFrame(handle, 1400);
}
Status frame(StackchanContext &ctx, uint16_t id) {
    if (id != handle || !active || !notice)
        return Status::ok({});
    notice = false;
    return paint(ctx);
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, dispose, end, frame, begin};
} // namespace
STACKCHAN_MOD(mod)
