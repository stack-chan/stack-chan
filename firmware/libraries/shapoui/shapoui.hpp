#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <shapoco/gfx2d/graphics2d.hpp>

static_assert(SHAPOGFX_FORMAT_RGB565, "ShapoUI requires SHAPOGFX_FORMAT_RGB565=1");

namespace shapoui {
namespace gfx = shapoco::gfx2d;

// Half-open coordinates in the widget viewport. The LCD offset is applied only at flush.
struct Rect {
    int x{}, y{}, w{}, h{};
    bool operator!=(Rect b) const { return x != b.x || y != b.y || w != b.w || h != b.h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    Rect intersect(Rect b) const {
        const int l = std::max(x, b.x), t = std::max(y, b.y);
        return {l, t, std::min(x + w, b.x + b.w) - l, std::min(y + h, b.y + b.h) - t};
    }
    void include(Rect b) {
        if (b.empty())
            return;
        if (empty()) {
            *this = b;
            return;
        }
        const int l = std::min(x, b.x), t = std::min(y, b.y);
        *this = {l, t, std::max(x + w, b.x + b.w) - l, std::max(y + h, b.y + b.h) - t};
    }
};

// The caller owns the RGB565 storage. Origins are in viewport coordinates.
struct Band {
    uint16_t* pixels;
    int width, height, stride, originX, originY;

    Band clip(Rect rect) const {
        const auto a = rect.intersect({originX, originY, width, height});
        if (a.empty())
            return {};
        return {pixels + (a.y - originY) * stride + (a.x - originX), a.w, a.h, stride, a.x, a.y};
    }

    gfx::Surface surface() const {
        return gfx::makeSurface(gfx::PixelFormat::RGB565, width, height, pixels, stride * sizeof(uint16_t));
    }

    void fill(Rect r, uint16_t color, uint8_t opacity = 255) const {
        gfx::Graphics2D target(surface());
        target.setOpacity(opacity);
        target.fillRect(r.x - originX, r.y - originY, r.w, r.h, gfx::rgb565ToColor(color));
    }
};

struct SliderStyle {
    int inset, trackY, knobWidth, knobHeight;
    uint16_t track, active, knob;

    void paint(Band band, Rect r, int percent) const {
        const int width = r.w - 2 * inset;
        if (width <= 0)
            return;
        const int x = r.x + inset, y = r.y + trackY;
        const int value = (width * std::clamp(percent, 0, 100) + 50) / 100;
        band.fill({x, y, width, 4}, track);
        if (value)
            band.fill({x, y, value, 4}, active);
        band.fill({x + value - knobWidth / 2, y + 2 - knobHeight / 2, knobWidth, knobHeight}, knob);
    }

    int percentAt(Rect r, int x) const {
        const int width = r.w - 2 * inset;
        return width <= 0 ? 0 : (std::clamp(x - r.x - inset, 0, width) * 100 + width / 2) / width;
    }
};

// Node indices start at zero. Parent 0 denotes the viewport, i+1 denotes node i.
struct Node {
    unsigned parent;
    Rect local;
    bool changed;
};

template<unsigned Capacity>
struct Projection {
    Rect dirty{};
    std::array<Rect, Capacity> bounds{}, visible{};
    std::array<unsigned char, Capacity> order{};
    static_assert(Capacity > 0 && Capacity <= 256);
    unsigned count{};

    // Parents precede children. Mark content and parent changes, including reordered nodes.
    // On failure discard this projection or rebuild it with a full invalidation before painting.
    template<class Read>
    bool layout(Rect viewport, unsigned size, Read read) {
        return layout(viewport, size, read, [](Rect, Rect) {});
    }

    // A caller with multiple damage rectangles can retain disjoint old/new bounds.
    template<class Read, class Invalidate>
    bool layout(Rect viewport, unsigned size, Read read, Invalidate invalidate) {
        if (size > Capacity)
            return false;
        std::array<unsigned short, Capacity> parents;
        for (unsigned i = 0; i < size; ++i) {
            const Node n = read(i);
            if (n.parent > i)
                return false;
            parents[i] = n.parent;
            const Rect parent = n.parent ? bounds[n.parent - 1] : viewport;
            const Rect clip = n.parent ? visible[n.parent - 1] : viewport;
            const Rect r{parent.x + n.local.x, parent.y + n.local.y, n.local.w, n.local.h};
            const Rect old = bounds[i];
            const Rect next = r.intersect(clip);
            const Rect prev = visible[i];
            if (n.changed || i >= count || old != r || prev != next) {
                invalidate(prev, next);
                dirty.include(prev);
                dirty.include(next);
            }
            bounds[i] = r;
            visible[i] = next;
        }
        for (unsigned i = size; i < count; ++i) {
            invalidate(visible[i], Rect{});
            dirty.include(visible[i]);
            visible[i] = {};
        }
        count = size;
        unsigned next = 0;
        auto visit = [&](auto& self, unsigned parent) -> void {
            for (unsigned i = parent; i < count; ++i)
                if (parents[i] == parent) {
                    order[next++] = i;
                    self(self, i + 1);
                }
        };
        visit(visit, 0);
        dirty = dirty.intersect(viewport);
        return true;
    }

    // Return count for a miss. Disabled controls can still block controls behind them.
    template<class Accept>
    unsigned hit(int x, int y, Accept accept) const {
        for (unsigned k = count; k; --k) {
            const unsigned i = order[k - 1];
            if (visible[i].contains(x, y) && accept(i))
                return i;
        }
        return count;
    }

    template<class Paint>
    void paint(Band band, Paint draw) const {
        for (unsigned k = 0; k < count; ++k) {
            const unsigned i = order[k];
            const Band canvas = band.clip(visible[i]);
            if (canvas.pixels)
                draw(i, canvas, bounds[i]);
        }
    }

    // The painter owns component state. Keep layout stable until all bands have been flushed.
    // Prepare lazily so clean, clipped and out-of-band nodes do no work.
    template<class Painter, class Flush>
    bool compose(uint16_t* pixels, size_t capacityPixels, Painter& painter, Flush flush) {
        std::array<bool, Capacity> prepared{};
        const bool ok = render(pixels, capacityPixels, [&](Band band) {
            paint(band, [&](unsigned i, Band canvas, Rect r) {
                if (!prepared[i]) {
                    painter.prepare(i, r);
                    prepared[i] = true;
                }
                painter.paint(i, canvas, r);
            });
            flush(band);
        });
        for (unsigned k = count; k; --k) {
            const unsigned i = order[k - 1];
            if (prepared[i])
                painter.finish(i);
        }
        return ok;
    }

    // A callback consumes each band synchronously before its storage is reused.
    template<class Draw>
    bool render(uint16_t* pixels, size_t capacityPixels, Draw draw) {
        const Rect area = dirty;
        if (area.empty())
            return true;
        if (!pixels || capacityPixels < size_t(area.w))
            return false;
        dirty = {};
        const int rows = std::min<size_t>(area.h, capacityPixels / area.w);
        for (int y = area.y; y < area.y + area.h; y += rows)
            draw(Band{pixels, area.w, std::min(rows, area.y + area.h - y), area.w, area.x, y});
        return true;
    }
};
} // namespace shapoui
