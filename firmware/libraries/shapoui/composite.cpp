// Host example. The LCD copy is only for pixel comparisons and optional RGB565 output.
#include "viewport3d.hpp"
#include <cassert>
#include <cstdio>
#include <string_view>
#include <vector>

using namespace shapoui;
namespace g3 = shapoco::gfx3d;
constexpr Rect screen{0, 0, 320, 240};
enum Layer { Background, Model, Overlay, Layers };
constexpr Node nodes[] = {
    {0, screen, false},
    {Background + 1, {34, 8, 252, 206}, false},
    {Background + 1, {68, 166, 184, 38}, false},
};
constexpr SliderStyle slider{18, 17, 10, 18, 0x4250, 0x44fb, 0xffff};

struct Demo {
    alignas(8) std::array<uint8_t, 65536> arena{};
    g3::Graphics3D renderer;
    std::array<g3::Material, 5> palette{};
    Viewport3D viewport{renderer};
    int value = 72;
    int starts = 0, slices = 0, finishes = 0;

    Demo() {
        const Rect size = nodes[Model].local;
        renderer.init(size.w, size.h, arena.data(), arena.size());
    }
    ~Demo() { renderer.deinit(); }

    void prepare(unsigned i, Rect r) {
        if (i != Model)
            return;
        ++starts;
        renderer.beginScene();
        renderer.setPerspectiveProjection(0.85f, float(r.w) / r.h, 1, 100);
        renderer.enableEnvironmentLight({0.68f, 0.68f, 0.74f, 1});
        renderer.loadIdentity();
        renderer.enableParallelLight({0.4f, -0.7f, -0.6f}, {0.55f, 0.55f, 0.55f, 1});
        renderer.translate(0, 0.18f, -6);
        renderer.rotate(0.23f, 1, 0, 0);
        renderer.rotate((value - 50) * 0.022f, 0, 1, 0);
        unsigned slot = 0;
        auto color = [&](float red, float green, float blue) {
            auto& material = palette[slot++];
            material.ambient = material.diffuse = {red, green, blue, 1};
            renderer.setMaterial(material);
        };
        color(0.12f, 0.31f, 0.46f);
        renderer.putCube({0, -1.35f, 0}, {1.7f, 0.62f, 1.2f});
        color(0.96f, 0.98f, 1);
        renderer.putCube({0, 0, 0}, {3.1f, 2.22f, 1.5f});
        color(0.025f, 0.06f, 0.14f);
        renderer.putCube({0, 0, 0.76f}, {2.82f, 1.94f, 0.05f});
        color(0.16f, 0.94f, 1);
        for (float x : {-0.68f, 0.68f})
            renderer.putCube({x, 0.1f, 0.8f}, {0.16f, 0.44f, 0.04f});
        renderer.putCube({0, -0.32f, 0.8f}, {0.48f, 0.08f, 0.04f});
        color(1, 0.44f, 0.1f);
        for (float x : {-1.62f, 1.62f})
            renderer.putCube({x, 0, 0}, {0.16f, 0.88f, 0.72f});
        renderer.endScene();
        viewport.prepare();
    }

    void paint(unsigned i, Band canvas, Rect r) {
        if (i == Model) {
            ++slices;
            viewport.paint(canvas, r);
            return;
        }
        gfx::Graphics2D g(canvas.surface());
        const int x = r.x - canvas.originX, y = r.y - canvas.originY;
        if (i == Background) {
            canvas.fill(r, 0xd77f);
            for (int row = 0; row < r.h; row += 16)
                for (int col = 0; col < r.w; col += 16)
                    g.fillRect(x + col, y + row, 2, 2, 0xff91bccf);
            g.fillEllipse(x + 68, y + 157, 184, 22, 0xff95bece);
        } else {
            g.fillRoundRect(x, y, r.w, r.h, 12, 0xff132438);
            slider.paint(canvas, r, value);
        }
    }

    void finish(unsigned i) {
        if (i == Model) {
            viewport.finish();
            ++finishes;
            const auto stats = renderer.getStats();
            assert(stats.triCount && !stats.triDropped && !stats.spanDropped);
        }
    }
};

int main(int argc, char** argv) {
    Demo demo;
    Projection<Layers> tree;
    if (!tree.layout(screen, Layers, [](unsigned i) { return nodes[i]; }))
        return 1;
    std::vector<uint16_t> lcd(screen.w * screen.h);
    auto draw = [&](int rows) {
        std::vector<uint16_t> buffer(screen.w * rows);
        const bool ok = tree.compose(buffer.data(), buffer.size(), demo, [&](Band band) {
            for (int y = 0; y < band.height; ++y)
                std::copy_n(band.pixels + y * band.stride, band.width,
                            lcd.data() + (band.originY + y) * screen.w + band.originX);
        });
        assert(ok);
    };
    draw(7);
    assert(demo.starts == 1 && demo.finishes == 1 && demo.slices > 1);
    assert(lcd[15 * screen.w + 40] == 0xd77f);
    assert(lcd[100 * screen.w + 160] != 0xd77f);
    assert(lcd[185 * screen.w + 102] == slider.active);

    const auto first = lcd;
    tree.dirty = screen;
    draw(screen.h);
    assert(lcd == first);
    draw(1);
    assert(demo.starts == 2 && demo.finishes == 2);
    // Repaint a narrow strip through the model with a nonzero source offset.
    tree.dirty = {126, 72, 81, 67};
    for (int y = 72; y < 139; ++y)
        std::fill_n(lcd.data() + y * screen.w + 126, 81, 0);
    draw(1);
    assert(lcd == first);
    assert(tree.hit(116, 185, [](unsigned) { return true; }) == Overlay);
    demo.value = slider.percentAt(tree.bounds[Overlay], 116);
    tree.dirty = tree.visible[Model];
    tree.dirty.include(tree.visible[Overlay]);
    draw(5);
    const auto rotated = lcd;
    assert(!std::equal(first.begin() + 48 * screen.w, first.begin() + 150 * screen.w,
                       rotated.begin() + 48 * screen.w));
    tree.dirty = screen;
    draw(screen.h);
    assert(lcd == rotated);

    if (argc == 2 && std::string_view(argv[1]) == "--frames") {
        for (int frame = 0; frame < 96; ++frame) {
            const int x = 112 + 2 * (frame < 48 ? frame : 96 - frame);
            demo.value = slider.percentAt(tree.bounds[Overlay], x);
            tree.dirty = tree.visible[Model];
            tree.dirty.include(tree.visible[Overlay]);
            draw(7);
            if (std::fwrite(lcd.data(), sizeof(uint16_t), lcd.size(), stdout) != lcd.size())
                return 1;
        }
    }
}
