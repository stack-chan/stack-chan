#pragma once
#include <lvgl.h>
namespace stackchan::graphics {
class LvglLease {
    inline static unsigned users{};
    inline static bool owned{};
    bool active{};

  public:
    LvglLease() = default;
    LvglLease(const LvglLease&) = delete;
    ~LvglLease() { release(); }
    void acquire() {
        if (active)
            return;
        if (!users) {
            owned = !lv_is_initialized();
            if (owned)
                lv_init();
        }
        ++users;
        active = true;
    }
    void release() {
        if (!active)
            return;
        active = false;
        if (!--users && owned)
            lv_deinit();
    }
};
} // namespace stackchan::graphics
