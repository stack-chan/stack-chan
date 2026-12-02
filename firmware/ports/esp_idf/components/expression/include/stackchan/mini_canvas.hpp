#pragma once
#include "stackchan/expression.hpp"
#include <cstddef>

namespace stackchan::expression {

class MiniCanvas {
    struct Storage;
    Storage *storage_ = nullptr;
    unsigned frame_ = 3;
    bool reserveStorage();
    void release();
    friend class DrawerModel;
    bool uploadSprite(const void *data, size_t size, uint16_t handle);
    bool present(const void *data, size_t size, uint16_t handle);
public:
    MiniCanvas() = default;
    MiniCanvas(const MiniCanvas &other);
    MiniCanvas &operator=(MiniCanvas other);
    ~MiniCanvas();
    bool visible() const { return frame_ < 3; }
    void draw(Surface surface) const;
};

}
