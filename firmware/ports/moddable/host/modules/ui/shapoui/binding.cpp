#include "main_view.hpp"
#include "face_damage.hpp"
#include "avatar3d.hpp"
#include "avatar3d/gestures.hpp"
#include "stackchan_widget_font.hpp"
#include "stackchan/chat_audioio_abi.h"
#include "esp_timer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include "xsmc.h"
#include "mc.defines.h"

#ifdef MODDEF_SHAPOUI_PARTS
extern "C" uint32_t benchmarkAvatarMs;
#endif

namespace {
using namespace stackchan;
using namespace stackchan::expression;
struct Display {
    views::MainView view;
    views::FaceDamage damage;
    shapoui::DirtyRegion<> pending{{0,0,320,240}};
    bool rebuilt = true;
    DrawerSnapshot menu;
    BalloonLayout speech;
    avatar3d::Renderer renderer;
    FaceMotion motion;
    Palette palette;
    Emotion emotion{};
    FaceDesign design = FaceDesign::simple;
    float left = 1, right = 1, mouth = 0;
    bool use3D = false;
    uint32_t ticks = 0, revision = 1, handStart = 0;
    char hand[32]{};
    shapoui::ComponentTree<32> tree;
    shapoui::Projection<32> projection;

    void arrange() {
        decltype(tree)::Cursor cursor{};
        projection.layout({0, 0, 320, 240}, tree.count, [&](unsigned i) {
            auto& n = tree.nodes[i];
            const auto p = tree.position(i, cursor);
            return shapoui::Node{n.parent, {p.x, p.y, n.bounds.width, n.bounds.height}, rebuilt};
        }, [&](shapoui::Rect old, shapoui::Rect next) { pending.moved(old, next); });
        projection.dirty = {};
        if (rebuilt && speech.lineCount)
            pending.add({speech.x, speech.y, speech.width, speech.height});
        rebuilt = false;
    }

    void paint(Surface s, bool panelOnly) {
        if (panelOnly) {
            view.paintPanel(s, menu);
            return;
        }
        auto avatar = [&](Surface target) {
            if (damage.valid) {
                damage.draw(target);
                return;
            }
            if (use3D) renderer.draw(target);
            else drawFaceDesign(target, design, emotion, left, right, mouth, palette, motion);
            if (hand[0])
                drawHandAnimation(target, hand, ticks - handStart, palette);
        };
        auto content = [&](Surface dst) {
            projection.paint({dst.pixels, dst.width, dst.height, dst.stride, dst.originX, dst.originY},
                             [&](unsigned i, shapoui::Band b, shapoui::Rect r) {
                const auto& n = tree.nodes[i];
                if (n.component != SUI_LABEL) b.fill(r, n.color);
                if (n.text[0])
                    widgets::drawText({b.pixels,b.width,b.height,b.stride,b.originX,b.originY},
                                      r.x,r.y,r.w,r.h,n.text,n.component == SUI_LABEL ? n.color : 0xffff);
            });
        };
        // Custom content is below the AppBar and Drawer, over the standard face.
        auto base = [&](Surface target) {
            avatar(target);
            if (tree.count) content(target);
        };
        auto empty = [](Surface) {};
        view.paint(s, menu, DrawerUpdate::full, speech, nullptr, palette, base, empty, empty);
    }
};
}

extern "C" {
void xs_shapo_delete(void* ptr) { delete static_cast<Display*>(ptr); }

static Display* display(xsMachine* the) {
    auto* d = static_cast<Display*>(xsmcGetHostDataValidate(xsThis, reinterpret_cast<void*>(xs_shapo_delete)));
    if (!d) xsUnknownError("closed display");
    return d;
}
void xs_shapo_create(xsMachine* the) {
    auto* d = new (std::nothrow) Display;
    if (!d) xsUnknownError("display allocation");
    xsmcSetHostData(xsThis, d);
}
void xs_shapo_close(xsMachine* the) {
    auto* d = display(the);
    xsmcSetHostData(xsThis, nullptr);
    delete d;
}
void xs_shapo_reset(xsMachine* the) {
    auto* d = display(the);
    if (d->speech.lineCount)
        d->pending.add({d->speech.x, d->speech.y, d->speech.width, d->speech.height});
    d->rebuilt = true;
    d->tree.count = 0;
    d->menu.count = 0;
    d->speech.lineCount = 0;
}
void xs_shapo_balloon(xsMachine* the) {
    auto* d = display(the);
    void* bytes;
    xsUnsignedValue length;
    xsmcGetBufferReadable(xsArg(0), &bytes, &length);
    auto* model = new (std::nothrow) BalloonModel;
    if (!model) xsUnknownError("balloon allocation");
    uint64_t revision = 0;
    const bool valid = model->show(bytes, length);
    if (valid) model->snapshot(revision, d->speech);
    delete model;
    if (!valid) xsRangeError("invalid balloon");
}
void xs_shapo_add(xsMachine* the) {
    auto* d = display(the);
    sui_request request{SUI_VERSION, SUI_CREATE, 0, {}};
    auto& n = request.node;
    n.session = 1;
    n.component = xsmcToInteger(xsArg(0));
    n.parent = xsmcToInteger(xsArg(1));
    n.bounds = {int16_t(xsmcToInteger(xsArg(2))), int16_t(xsmcToInteger(xsArg(3))),
                int16_t(xsmcToInteger(xsArg(4))), int16_t(xsmcToInteger(xsArg(5)))};
    n.color = xsmcToInteger(xsArg(6));
    n.layout = xsmcToInteger(xsArg(7));
    n.gap = xsmcToInteger(xsArg(8));
    n.padding = xsmcToInteger(xsArg(9));
    const auto* text = xsmcToString(xsArg(10));
    if (strlen(text) >= sizeof(n.text)) xsRangeError("component text too long");
    strcpy(n.text, text);
    if (!d->tree.apply(request)) xsRangeError("invalid component or full tree");
    xsmcSetInteger(xsResult, n.id);
}
void xs_shapo_row(xsMachine* the) {
    auto& menu = display(the)->menu;
    if (menu.count >= menu.buttons.size()) xsRangeError("drawer full");
    auto& b = menu.buttons[menu.count];
    auto* text = xsmcToString(xsArg(0));
    if (strlen(text) >= sizeof(b.label)) xsRangeError("drawer label too long");
    strcpy(b.label, text);
    auto* icon = xsmcToString(xsArg(1));
    if (strlen(icon) >= sizeof(b.icon)) xsRangeError("drawer icon too long");
    strcpy(b.icon, icon);
    auto& item = menu.items[menu.count];
    item.spec.adopt(nullptr);
    if (xsmcToBoolean(xsArg(2))) {
        auto* options = new (std::nothrow) DrawerOptions;
        if (!options) xsUnknownError("drawer allocation");
        options->kind = SC_DRAWER_TOGGLE;
        item.spec.adopt(std::unique_ptr<DrawerOptions>(options));
        item.active = xsmcToBoolean(xsArg(3));
    }
    ++menu.count;
}
void xs_shapo_hit(xsMachine* the) {
    auto* d = display(the);
    const auto i = d->projection.hit(xsmcToInteger(xsArg(0)), xsmcToInteger(xsArg(1)),
                                    [&](unsigned i) { return d->tree.nodes[i].component == SUI_BUTTON; });
    xsmcSetInteger(xsResult, i == d->projection.count ? 0 : i + 1);
}
void xs_shapo_prepare(xsMachine* the) {
    auto* d = display(the);
    auto& m = d->menu;
    m.appBarVisible = xsmcToBoolean(xsArg(0));
    const bool opened = xsmcToBoolean(xsArg(1));
    const int scroll = xsmcToInteger(xsArg(2));
    if (m.opened != opened || (opened && (d->rebuilt || m.scroll != scroll)))
        d->pending.add({drawerOpenX, 0, 320 - drawerOpenX, 240});
    m.opened = opened;
    m.drawerEdge = m.opened ? drawerOpenX : drawerHiddenX;
    m.scroll = scroll;
    m.chatState = xsmcToBoolean(xsArg(3)) ? SC_CHAT_UI_CONNECTING : 0;
    m.hour = xsmcToInteger(xsArg(4));
    m.minute = xsmcToInteger(xsArg(5));
    m.batteryPercent = xsmcToInteger(xsArg(6));
    d->emotion = Emotion(xsmcToInteger(xsArg(7)));
    d->left = xsmcToNumber(xsArg(8));
    d->right = xsmcToNumber(xsArg(9));
    d->mouth = xsmcToNumber(xsArg(10));
    d->motion = {{float(xsmcToNumber(xsArg(11))),float(xsmcToNumber(xsArg(12)))},
                 {float(xsmcToNumber(xsArg(13))),float(xsmcToNumber(xsArg(14)))},
                 int16_t(xsmcToInteger(xsArg(15)))};
    d->palette = {uint16_t(xsmcToInteger(xsArg(16))),uint16_t(xsmcToInteger(xsArg(17)))};
    d->design = faceDesign(xsmcToString(xsArg(18))).value_or(FaceDesign::simple);
#ifdef MODDEF_SHAPOUI_PARTS
    d->ticks = benchmarkAvatarMs;
#else
    d->ticks = esp_timer_get_time() / 1000;
#endif
    const auto* hand = xsmcToString(xsArg(19));
    if (strlen(hand) >= sizeof(d->hand)) xsRangeError("hand name");
    if (strcmp(d->hand, hand)) {
        strcpy(d->hand, hand);
        d->handStart = d->ticks;
    }
    const int gesture = xsmcToInteger(xsArg(20));
    if (gesture != m.avatarScene) ++d->revision;
    m.avatarScene = gesture;
    d->use3D = d->renderer.prepare({gesture,d->revision,d->ticks,d->emotion,d->left,d->right,d->mouth,
                                     d->mouth > .05f,d->motion,d->palette,xsmcToBoolean(xsArg(21))}, {});
#ifdef MODDEF_SHAPOUI_VIEWPORT
    if (gesture >= 0 && !d->use3D) xsUnknownError("3D fallback");
#endif
    d->view.layout(m,d->speech,nullptr,false);
    d->arrange();
    if (d->use3D && !d->hand[0]) {
        d->damage.viewport(m, d->palette, d->renderer.damage());
        return;
    }
    const bool simple = !d->use3D && d->design == FaceDesign::simple;
    d->damage.update(m, {d->left, d->right, d->mouth, d->motion, d->emotion, d->palette}, simple,
                     d->hand, d->ticks - d->handStart);
}
// Caller supplies scratch storage for four [x,y,w,h] entries. A failed
// transfer must force a complete refresh before relying on the snapshot again.
void xs_shapo_regions(xsMachine* the) {
    auto* d = display(the);
    void* data;
    xsUnsignedValue capacity;
    xsmcGetBufferWritable(xsArg(0), &data, &capacity);
    auto& region = d->damage.region;
    if (capacity < region.areas.size() * 4 * sizeof(int16_t) || (uintptr_t(data) & 1))
        xsRangeError("invalid region buffer");
    if (xsmcToBoolean(xsArg(1))) region.full();
    for (unsigned i = 0; i < d->pending.count; ++i)
        region.add(d->pending.areas[i]);
    d->pending.clear();
    auto* out = static_cast<int16_t*>(data);
    for (unsigned i = 0; i < region.count; ++i) {
        const auto r = region.areas[i];
        *out++ = r.x;
        *out++ = r.y;
        *out++ = r.w;
        *out++ = r.h;
    }
    xsmcSetInteger(xsResult, region.count);
}
void xs_shapo_band(xsMachine* the) {
    auto* d = display(the);
    int x=xsmcToInteger(xsArg(1)), y=xsmcToInteger(xsArg(2));
    int w=xsmcToInteger(xsArg(3)), h=xsmcToInteger(xsArg(4));
    void* memory;
    xsUnsignedValue length;
    xsmcGetBufferWritable(xsArg(0), &memory, &length);
    if (w<=0 || h<=0 || w>320 || h>240 || x<0 || x>320-w || y<0 || y>240-h ||
        length < unsigned(w*h*2) || (uintptr_t(memory)&1))
        xsRangeError("invalid display band");
    auto* p = static_cast<uint16_t*>(memory);
    std::fill_n(p,w*h,d->palette.secondary);
    d->paint({p,w,h,w,x,y}, d->menu.opened && x >= drawerOpenX);
    for (int i=0;i<w*h;++i) p[i] = __builtin_bswap16(p[i]);
}
}
