#pragma once
#include "shapoui.hpp"
#include <shapoco/gfx3d/gfx3d.hpp>

namespace shapoui {
// Each active viewport borrows its own renderer, initialized at the full node size.
// The caller builds the scene before prepare() and keeps it stable until finish().
struct Viewport3D {
    shapoco::gfx3d::Graphics3D& renderer;

    // The owner retains the pixels. A key describes the resolved scene and camera,
    // not the wall clock. Publish only after all layers have been composited.
    template<class Key>
    struct Cache {
        Key previous{};
        Rect bounds{}, dirty{};
        bool valid = false;

        bool reuse(const Key& key) {
            if (!valid || !(key == previous)) return false;
            dirty = {};
            return true;
        }
        void publish(const Key& key, Rect viewport, Rect projected) {
            projected = projected.intersect(viewport);
            dirty = valid ? bounds : viewport;
            dirty.include(projected);
            bounds = projected;
            previous = key;
            valid = true;
        }
    };

    // A retained RGB565 face needs its old ink erased; an overlay preserves the Canvas.
    enum class Background { transparent, black };

    void prepare(Background background = Background::transparent) {
        if (background == Background::black)
            renderer.setClearColor({0, 0, 0, 1});
        else
            renderer.disableClear();
        renderer.beginRender();
    }

    void paint(Band canvas, Rect bounds) {
        renderer.render(canvas.originX - bounds.x, canvas.originY - bounds.y,
                        canvas.width, canvas.height, canvas.surface());
    }

    void finish() { renderer.endRender(); }
};
} // namespace shapoui
