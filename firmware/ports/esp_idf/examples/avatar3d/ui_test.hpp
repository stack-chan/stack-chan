#pragma once
#include "main/stage.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

void verifyUI(face::Canvas& screen, face::Graphics3D& gfx) {
    using namespace ui;
    MenuState m;
    Display display;
    std::vector<uint16_t> retained(480 * 480), lcd(480 * 480);
    face::Canvas partial{retained.data(), 480, 480};
    auto verify = [&](face::Pose pose, int frame) {
        partial.renderer = screen.renderer;
        auto rect = display.render(partial, pose, m);
        for (int y = rect.y; y < rect.b; y++)
            std::copy_n(retained.data() + 480 * y + rect.x, rect.r - rect.x, lcd.data() + 480 * y + rect.x);
        for (int i = 0; i < 480 * 480; i++)
            if (lcd[i] != screen.pixels[i]) {
                fprintf(stderr, "frame %d at %d,%d retained=%x full=%x\n", frame, i % 480, i / 480, lcd[i],
                        screen.pixels[i]);
                abort();
            }
    };
    auto swipe = [&](int x, int y, int u, int v) {
        static uint32_t start = 0;
        start += 500;
        m.update(start, 1, x, y);
        m.update(start + 40, 1, u, v);
        m.update(start + 80);
        m.update(start + 300);
    };
    swipe(100, 28, 100, 160);
    assert(m.panel == Hidden && m.controls.manual);
    m = {};
    swipe(451, 210, 260, 210);
    assert(m.panel == Hidden && m.controls.manual);
    m = {};
    swipe(200, 10, 330, 12);
    swipe(475, 140, 470, 360);
    assert(m.panel == Hidden && !m.controls.manual);
    swipe(220, 27, 224, 59);
    assert(m.panel == Bar && !m.controls.manual);
    swipe(260, 65, 260, 2);
    assert(m.panel == Hidden);
    swipe(452, 300, 330, 301);
    assert(m.panel == Drawer);
    swipe(300, 440, 380, 90);
    assert(m.scroll == m.limit && m.panel == Drawer);
    swipe(300, 418, 300, 418);
    assert(!m.enabled[2]);
    swipe(300, 95, 340, 450);
    assert(m.scroll == 0 && m.panel == Drawer);
    swipe(300, 300, 390, 290);
    assert(m.panel == Hidden && !m.controls.manual);
    swipe(220, 10, 220, 80);
    swipe(325, 50, 325, 50);
    assert(m.panel == Drawer);
    swipe(322, 250, 322, 250);
    assert(m.panel == Hidden && m.controls.held.yaw < 0);
    swipe(475, 130, 340, 130);
    swipe(430, 50, 430, 50);
    assert(m.panel == Hidden);
    swipe(200, 5, 200, 90);
    swipe(130, 240, 130, 240);
    assert(m.panel == Hidden);
    swipe(470, 5, 470, 80);
    assert(m.panel == Bar);
    swipe(70, 44, 70, 44);
    assert(!m.controls.manual);
    swipe(470, 5, 300, 5);
    assert(m.panel == Drawer);
    swipe(316, 390, 325, 322);
    assert(m.scroll == 68);
    swipe(350, 120, 350, 410);
    assert(m.scroll == 0);
    swipe(370, 111, 370, 111);
    assert(!m.controls.manual && m.panel == Hidden);
    puts("edges, direction, scroll bounds, switch, preset, X and outside tap passed");

    m = {};
    std::vector<uint16_t> baseline(480 * 480);
    for (int t = 0; t < 12000; t += 40) {
        screen.renderer = t >= 4000 ? &gfx : nullptr;
        screen.draw(face::sample(t));
        std::copy_n(screen.pixels, baseline.size(), baseline.data());
        auto pose = m.update(t);
        screen.renderer = m.use3d(t, pose) ? &gfx : nullptr;
        screen.draw(pose);
        Overlay{screen.pixels}.paint(m);
        verify(pose, t);
        assert(std::equal(baseline.begin(), baseline.end(), screen.pixels));
    }
    puts("hidden UI: 300/300 frames identical to original");
    m = {};
    auto f = fopen("ui.raw", "wb");
    assert(f);
    std::vector<uint16_t> header;
    float firstYaw = 0;
    std::vector<uint16_t> drawerHeader;
    for (int frame = 0; frame < 200; frame++) {
        int now = 4000 + frame * 40;
        int n = 0, x = 0, y = 0;
        auto drag = [&](int first, int last, int x1, int y1, int x2, int y2) {
            if (frame < first || frame > last)
                return;
            n = 1;
            x = x1 + (x2 - x1) * (frame - first) / (last - first);
            y = y1 + (y2 - y1) * (frame - first) / (last - first);
        };
        drag(10, 17, 232, 6, 232, 136);
        drag(53, 60, 205, 68, 205, 2);
        drag(94, 102, 475, 218, 295, 218);
        drag(127, 141, 354, 420, 342, 123);
        drag(149, 151, 416, 354, 416, 354);
        drag(164, 172, 314, 262, 465, 260);
        auto pose = m.update(now, n, x, y);
        assert(!m.controls.manual);
        screen.renderer = m.use3d(now, pose) ? &gfx : nullptr;
        screen.draw(pose);
        Overlay layer{screen.pixels};
        layer.paint(m);
        verify(pose, frame);
        if (frame == 23 || frame == 48) {
            assert(m.panel == Bar && m.reveal == 1);
            auto a = screen.pixels + 480 * 12;
            if (frame == 23) {
                header.assign(a, a + 480 * 71);
                firstYaw = pose.yaw;
            } else
                assert(std::equal(header.begin(), header.end(), a) && fabsf(firstYaw - pose.yaw) > .12f);
        }
        if (frame == 115 || frame == 155) {
            assert(m.panel == Drawer && m.reveal == 1);
            std::vector<uint16_t> current;
            for (int y = 14; y < 79; y++) {
                auto p = screen.pixels + y * 480;
                current.insert(current.end(), p + 232, p + 446);
            }
            if (frame == 115) {
                assert(m.scroll == 0);
                drawerHeader = current;
                firstYaw = pose.yaw;
            } else
                assert(current == drawerHeader && fabsf(firstYaw - pose.yaw) > .2f);
        }
        if (frame == 155)
            assert(m.scroll == m.limit && !m.enabled[1]);
        if (frame == 185)
            assert(m.panel == Hidden);
        if (n) {
            layer.dot(x, y, 11, ink);
            layer.dot(x, y, 8, rgb(0xf27645));
        }
        assert(fwrite(screen.pixels, 2, 480 * 480, f) == 480 * 480);
    }
    fclose(f);
    puts("fixed bar over rotating face, drawer motion, switch and close passed");
}
