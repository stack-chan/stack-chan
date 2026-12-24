#include "main/replay.hpp"
#include "main/stage.hpp"
#include "stackchan/expression.hpp"
#include "ui_test.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
extern "C" const uint8_t _binary_sprites_bin_start[]{0};

int main() {
    std::vector<uint16_t> pixels(480 * 480), reference(320 * 240);
    face::Canvas screen{pixels.data(), 320, 240};
    for (int happy : {0, 1})
        for (int i = -1; i <= 12; i++) {
            face::Pose p;
            p.left = p.mouth = i / 12.f;
            p.right = 1 - p.left;
            if (i < 0)
                p = {};
            p.smile = happy;
            screen.draw(p);
            std::fill(reference.begin(), reference.end(), 0);
            using namespace stackchan;
            using namespace stackchan::expression;
            drawFace({reference.data(), 320, 240, 320, 0, 0}, happy ? Emotion::happy : Emotion::neutral,
                     p.left, p.right, p.mouth, {65535, 0}, {});
            int diff = 0;
            for (int j = 0; j < 320 * 240; j++)
                diff += pixels[j] != reference[j];
            printf("happy %d step %d diff %d\n", happy, i, diff);
            if (diff)
                return 1;
        }
    for (unsigned ms = 0; ms < 2400; ms++) {
        scene::Rig rig(ms), next(ms + 1);
        for (int j = ui::Mic; j < ui::Reset; j++)
            for (int side : {0, 1}) {
                auto g = ui::Gesture(j);
                auto p = rig.wrist(g, side), q = next.wrist(g, side);
                if (ui::usesHand(g, side)) {
                    assert(p.x >= 68 && p.x <= 412 && p.y >= 68 && p.y <= 412);
                }
                assert(std::abs(p.x - q.x) < 3 && std::abs(p.y - q.y) < 3);

                if (g == ui::Lever) {
                    auto grip = scene::project(rig.knob(side));
                    float dx = 139 + 202 * side - grip.x, dy = 433 - grip.y;
                    float scale = 26 / hypotf(dx, dy);
                    assert(hypotf(p.x - grip.x - scale * dx, p.y - grip.y - scale * dy) < .01f);
                    assert(p.x >= 68 && p.x <= 412);
                }
                if (g == ui::Keys && rig.press(side) > .1f)
                    assert(rig.finger(side) == rig.key(side));
            }
    }
    scene::Rig rest(0), drink(1500);
    assert(fabsf(rest.cupAngle() * 180 / scene::pi + 20) < .01f);
    assert(fabsf(drink.cupAngle() * 180 / scene::pi - 55) < .01f);
    assert(drink.cup(0, 0, 60).y < 282 && rest.cup(0, 0, 60).y > 282);
    assert(drink.cup(0, 90).y < rest.cup(0, 90).y);
    for (int ms = 0; ms < 2400; ms++) {
        scene::Rig r(ms);
        auto checkGrip = [&](ui::Gesture g, int side, float dx, float dy) {
            auto h = hands::sample(g, ms, side);
            float dot = (side ? 1 : -1) * sinf(h.roll) * dx + cosf(h.roll) * dy;
            assert(fabsf(dot) < .001f * hypotf(dx, dy));
        };
        checkGrip(ui::Mic, 1, r.micAxis().x, r.micAxis().y);
        checkGrip(ui::Loupe, 1, 48, 69);
        checkGrip(ui::Whisk, 1, 55, -68);
        checkGrip(ui::Paint, 1, .574f, -.819f);
        for (int side : {0, 1}) {
            auto k = r.knob(side);
            checkGrip(ui::Lever, side, 139 + 202 * side - k.x, 433 - k.y);
        }
        if (ms >= 640 && ms <= 1760 && ms % 160 == 0) {
            auto src = r.can(-157, -58);
            for (int i = 0; i < 15; i++) {
                auto prev = r.drop(src, i / 15.f), next = r.drop(src, (i + 1) / 15.f);
                assert(next.y > prev.y && next.x >= prev.x);
            }
        }
        auto hand = r.wrist(ui::Mug, 1);
        auto grip = r.cup(101, 45);
        assert(hypotf(hand.x - grip.x, hand.y - grip.y) < 2);
        for (auto g : {ui::Keys, ui::DJ, ui::Camera})
            for (int side : {0, 1}) {
                if ((g == ui::DJ && !side) || (g == ui::Camera && side))
                    continue;
                auto p = hands::sample(g, ms, side);
                auto rotation =
                    face::mat4f::rotation(p.roll, {0, 0, 1}) * face::mat4f::rotation(p.yaw, {0, 1, 0});
                auto tip = rotation.transformDir({-13, 28, -2});
                float x = p.x + 68 + (side ? 1 : -1) * 1.31f * tip.x, y = p.y + 68 - 1.31f * tip.y;
                if (g == ui::Camera)
                    assert(hypotf(x - 172, y - (r.camera().y - 81 + 16 * r.shutter())) < 1);
                if (g == ui::DJ)
                    assert(hypotf(x - r.fader(), y - 429) < 1);
                if (g == ui::Keys)
                    assert(hypotf(x - (45 + 26 * r.finger(side)), y - (345 + 28 * r.press(side))) < 1);
            }
    }
    puts("Perpendicular grips and downward water paths passed");
    puts("Mug pitch and grip, shutter, DJ fader and keyboard fingertip tests passed");
    puts("Continuous wrists, pressed key alignment: 2400 samples passed");
    for (bool hand : {false, true}) {
        ui::MenuState m;
        m.cycling = true;
        m.gesture = ui::Frown;
        m.gestureStart = 0xffffff00u;
        m.advance(m.gestureStart + ui::MenuState::period * (ui::sceneCount + 2) + 1);
        assert(m.gesture == ui::Worried);
        m.panel = ui::Drawer;
        m.handTab = hand;
        m.sceneTab = !hand;
        m.hitX = 330;
        m.hitY = hand ? 116 : 238;
        m.tap(30000);
        assert(!m.cycling && m.gesture == (hand ? ui::Clap : ui::Angry));
    }
    puts("Cycle override, skipped frames and timer rollover passed");
    face::Graphics3D gfx;
    std::vector<uint8_t> arena(262144);
    gfx.init(480, 480, arena.data(), arena.size());
    screen.w = screen.h = 480;
    verifyUI(screen, gfx);
    static hands::Stage stage;
    static uint16_t cache[hands::size * hands::size];
    stage.cache = cache;
    stage.tile.init();
    ui::MenuState menu;
    ui::Display display;
    screen.previous = {0, 0, 480, 480};
    std::vector<uint16_t> frame(480 * 480), full(480 * 480);
    face::Canvas ref{full.data(), 480, 480};
    auto file = fopen("hands.raw", "wb");
    assert(file);
    constexpr int start = 500 + ui::MenuState::sceneRows * 90;
    for (int i = 0; i < start + cycleFrames; i++) {
        unsigned t = 40 * i;
        int n = 0, x = 0, y = 0;
        if (i < 500)
            gestureReplay(i, n, x, y);
        else if (i >= start) {
            if (i == start)
                menu = {};
            cycleReplay(i - start, n, x, y);
        } else {
            int item = (i - 500) / 90, k = (i - 500) % 90;
            if (k < 7) {
                n = 1;
                x = 479 - 42 * k;
                y = 214;
            }
            if (item == 0 && k == 10) {
                n = 1;
                x = 381;
                y = 45;
            }
            if ((item >= 5 && (item - 5) % 4 == 0) && k >= 10 && k <= 17) {
                n = 1;
                x = 362;
                y = 440 - 35 * (k - 10);
            }
            if (k == 21) {
                n = 1;
                x = 337;
                y = 177 + item * 61 - menu.scroll;
            }
            if ((item == 1 || item == 3) && k >= 62 && k < 78) {
                n = 1;
                x = 230 + (k - 62) * 6;
                y = 205 - (k - 62) * 2;
            }
        }
        bool grabbed = stage.motion.handle(menu, n, x, y);
        auto p = menu.update(t, grabbed ? 0 : n, x, y);
        stage.motion.update(menu, t);
        if (!menu.controls.manual)
            p.y += 72 * std::max(0.f, p.pitch);
        screen.renderer = ref.renderer = menu.use3d(t, p) ? &gfx : nullptr;
        auto dirty = display.render(screen, p, menu);
        ref.draw(p);
        scene::paint(ref, menu);
        ui::Overlay{full.data()}.paint(menu);
        auto send = [&](face::Rect r, int sx, int sy, int stride, uint16_t* src) {
            assert(r.x >= sx && r.y >= sy && r.r <= sx + stride && r.b <= sy + stride);
            for (int y = r.y; y < r.b; y++)
                std::copy_n(src + (y - sy) * stride + r.x - sx, r.r - r.x, frame.data() + 480 * y + r.x);
        };
        stage.paint(dirty, screen, menu, send, [] { return 0; });
        for (int side : {1 - stage.motion.front, stage.motion.front}) {
            auto h = stage.motion.current[side];
            if (!h.visible)
                continue;
            stage.tile.draw(side, h, full.data(), menu, {}, nullptr, ref.bookMask);
            for (int y = 0; y < hands::size; y++)
                std::copy_n(stage.tile.color + y * hands::size, hands::size,
                            full.data() + (y + h.y) * 480 + h.x);
        }
        if (frame != full) {
            auto at = std::mismatch(frame.begin(), frame.end(), full.begin()).first - frame.begin();
            fprintf(stderr, "Mismatch frame %d at %d %d\n", i, int(at % 480), int(at / 480));
            abort();
        }
        if (i >= 500 && i < start && (i - 500) % 90 == 32) {
            int item = (i - 500) / 90;
            assert(menu.gesture == (item == ui::sceneCount ? ui::None : ui::Gesture(ui::Frown + item)));
            auto g = menu.gesture;
            bool focus = g == ui::Book || g == ui::Lever || g == ui::Wheel || g == ui::Paint ||
                         g == ui::Water || g == ui::Loupe;
            assert((p.brow != 0) == (item < 3 || focus));
            if (g == ui::Mic || g == ui::Guitar || g == ui::Keys || g == ui::Bongo || g == ui::DJ)
                assert(p.smile == 1);
            if (g == ui::None)
                assert(!p.smile);
            assert(stage.motion.current[1].visible ==
                   (item >= 6 && item < ui::sceneCount && ui::usesHand(menu.gesture, 1)));
            assert(stage.motion.current[0].visible ==
                   (item >= 6 && item < ui::sceneCount && ui::usesHand(menu.gesture, 0)));
        }
        if (i == 40)
            assert(menu.handTab && menu.panel == ui::Drawer);
        if (i == 60)
            assert(menu.gesture == ui::Clap);
        if (i == 166)
            assert(menu.gesture == ui::Think && !stage.motion.current[0].visible);
        if (i == 260)
            assert(menu.gesture == ui::Janken);
        if (i == 395)
            assert(menu.gesture == ui::Free && stage.motion.current[0].x == 154 &&
                   stage.motion.current[1].x == 173);
        if (i == 450)
            assert(menu.gesture == ui::None);
        if (i == 495)
            assert(menu.gesture == ui::Demo);
        if (i >= start + 26 && i < start + cycleFrames - 18) {
            assert(menu.cycling);
            assert(menu.gesture == ui::Gesture(ui::Frown + ((i - start - 26) / 60) % ui::sceneCount));
        }
        if (i >= start + cycleFrames - 18)
            assert(!menu.cycling && menu.gesture == ui::None);
        if (i >= start)
            assert(fwrite(frame.data(), 2, 480 * 480, file) == 480 * 480);
    }
    fclose(file);
    puts("hands, scenes, loop and stop: 3670 frames, UI coverage and LCD damage passed");
    face::Controls controls;
    assert(controls.update(1000, 0).y > 3.9f);
    controls.update(1200, 1, 100, 100);
    face::Pose turned = controls.update(1240, 1, 200, 160);
    assert(turned.yaw > .59f && turned.pitch > .35f);
    controls.update(1280, 2, 100, 200, 200, 200);
    face::Pose enlarged = controls.update(1320, 2, 70, 200, 230, 200);
    assert(enlarged.zoom > 1.25f && enlarged.yaw == turned.yaw);
    face::Pose smaller = controls.update(1360, 2, 100, 260, 200, 260);
    assert(smaller.zoom < .75f);
    assert(controls.update(1400, 1, 260, 260).yaw == turned.yaw);
    controls.update(1440, 0);
    controls.update(1600, 1, 220, 220);
    controls.update(1680, 0);
    controls.update(1800, 1, 223, 220);
    controls.update(1880, 0);
    face::Pose reset = controls.update(6000, 0);
    assert(reset.zoom == 1 && reset.yaw == 0 && reset.pitch == 0 && reset.z == 0);
    assert(controls.update(7000, 0).y < -3.9f);
    puts("drag, pinch, parallel drag, release, double tap and breathing passed");
    return 0;
}
