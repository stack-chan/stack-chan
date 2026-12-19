#pragma once
#include <lvgl.h>
#ifdef STACKCHAN_SHAPOGFX_UI
#include "stackchan_shapo_ui.hpp"
#endif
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
            if (owned) {
                lv_init();
#ifdef STACKCHAN_SHAPOGFX_UI
                widgets::shapo::install();
#endif
            }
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
