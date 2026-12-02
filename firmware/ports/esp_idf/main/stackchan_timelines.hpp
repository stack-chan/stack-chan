#pragma once
#include "stackchan/drawer_model.hpp"
#include "stackchan_lvgl.hpp"
namespace stackchan::animation {
class Renderer {
    struct Slot {
        struct Storage;
        std::unique_ptr<Storage> timeline;
        uint32_t handle{}, revision{}, start{}, duration{};
        Values values{};
        graphics::LvglLease runtime;
        void clear();
        void begin(const Command&, uint32_t);
        Slot();
        ~Slot();
    };
    std::array<Slot, Timelines::capacity> slots_;

  public:
    void tick(expression::DrawerModel&, uint32_t nowMs);
};
} // namespace stackchan::animation
