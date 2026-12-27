#pragma once
#include "stackchan/drawer_model.hpp"

namespace stackchan::animation {
class Renderer {
    struct Slot {
        uint32_t handle{}, revision{}, start{};
        Values initial{};
        void begin(const Command&, uint32_t now);
        bool sample(Command&, uint32_t now) const;
    };
    std::array<Slot, Timelines::capacity> slots_;

  public:
    void tick(expression::DrawerModel&, uint32_t nowMs);
};
} // namespace stackchan::animation
