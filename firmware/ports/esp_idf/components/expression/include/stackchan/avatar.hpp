#pragma once
#include "stackchan/expression.hpp"
#include <memory>

namespace stackchan::expression {
class Avatar {
public:
    virtual ~Avatar() = default;
    virtual bool prepare(Emotion, float left, float right, float mouth, Palette, FaceMotion, uint32_t elapsed) = 0;
    virtual void draw(Surface) const = 0;
};
std::shared_ptr<Avatar> loadImageAvatar(const void* bytes, size_t length);
std::shared_ptr<Avatar> loadAvds(const void* bytes, size_t length);
}
