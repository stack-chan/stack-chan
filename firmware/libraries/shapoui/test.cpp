#include "dirty_region.hpp"
#include <cassert>
#include <vector>

using namespace shapoui;

int main() {
    {
        Projection<2> p;
        DirtyRegion<2> changes{{0,0,100,60}};
        Rect box{-10,10,30,20};
        auto layout = [&](unsigned n) {
            changes.clear();
            assert(p.layout(changes.viewport, n, [&](unsigned) { return Node{0,box,false}; },
                            [&](Rect from, Rect to) { changes.moved(from,to); }));
        };
        layout(1);
        assert(changes.count == 1 && changes.areas[0].w == 20);
        layout(1);
        assert(!changes.count);
        box.x = 80;
        layout(1);
        assert(changes.count == 2);
        uint16_t buffer[100];
        int area = 0;
        auto draw = [&](Band b) { area += b.width * b.height; };
        assert(!changes.render(buffer,19,draw) && area == 0);
        assert(changes.render(buffer,100,draw) && area == 800);
        changes.add({40,10,10,20});
        assert(changes.count == 1 && !(changes.areas[0] != changes.viewport));
        layout(0);
        assert(changes.count == 1 && changes.areas[0].x == 80);
    }
    constexpr Rect screen{0, 0, 96, 48};
    constexpr SliderStyle slider{6, 8, 8, 12, 0x2222, 0xaaaa, 0xffff};
    Projection<4> tree;
    Node nodes[] = {
        {0, {4, 2, 80, 40}, false},
        {0, {60, 6, 26, 20}, false},
        {1, {-2, 4, 90, 20}, false},
    };
    auto layout = [&](unsigned count) {
        assert(tree.layout(screen, count, [&](unsigned i) { return nodes[i]; }));
    };
    layout(3);
    auto hit = [&](int x) { return tree.hit(x, 14, [](unsigned i) { return i != 0; }); };
    assert(hit(3) == tree.count);
    assert(hit(4) == 2);
    assert(hit(65) == 1); // Later sibling covers the entire earlier subtree.
    assert(slider.percentAt(tree.bounds[2], 47) == 50);
    std::vector<uint16_t> frame(screen.w * screen.h);
    auto render = [&](int rows) {
        std::vector<uint16_t> buffer(rows * screen.w);
        assert(tree.render(buffer.data(), buffer.size(), [&](Band band) {
            band.fill(screen, 0);
            tree.paint(band, [&](unsigned i, Band canvas, Rect bounds) {
                if (i == 2)
                    slider.paint(canvas, bounds, 50);
                else
                    canvas.fill(bounds, i == 0 ? 0x001f : 0xf800);
            });
            for (int y = 0; y < band.height; ++y)
                std::copy_n(band.pixels + y * band.stride, band.width,
                            frame.data() + (band.originY + y) * screen.w + band.originX);
        }));
    };
    render(1);
    assert(frame[15 * screen.w + 47] == 0xffff);
    assert(frame[15 * screen.w + 65] == 0xf800);
    layout(3);
    assert(tree.dirty.empty());
    nodes[0].local.x += 7;
    layout(3);
    render(2);
    assert(frame[15 * screen.w + 47] != 0xffff);
    assert(frame[15 * screen.w + 54] == 0xffff);
    layout(2);
    render(3);
    assert(frame[15 * screen.w + 47] == 0x001f);
    assert(frame[15 * screen.w + 4] == 0);
    layout(3);
    render(2);
    const auto partial = frame;
    std::fill(frame.begin(), frame.end(), 0x1234);
    tree.dirty = screen;
    render(screen.h);
    assert(frame == partial);
}
