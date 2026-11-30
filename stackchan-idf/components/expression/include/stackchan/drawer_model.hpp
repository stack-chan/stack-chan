#pragma once
#include "../../../../sdk/include/stackchan/mod_abi.h"
#include "stackchan/expression.hpp"
#include <array>
#include <cstddef>
#include <mutex>

namespace stackchan::expression {
struct DrawerSnapshot {
    std::array<sc_drawer_button, 16> buttons{};
    unsigned count = 0;
    int scroll = 0, pressed = -1;
    bool opened = false;
};
struct DrawerHit {
    bool consumed;
    uint16_t actionId;
};
class DrawerModel {
    mutable std::mutex lock_;
    DrawerSnapshot state_;
    int downX_ = 0, downY_ = 0, scrollStart_ = 0;
    bool captured_ = false, dragged_ = false;
    void moved(int x, int y);

  public:
    bool setDrawerButtons(const void *data, size_t size);
    bool addDrawerButton(const void *data, size_t size);
    bool removeDrawerButton(std::string_view key);
    void openDrawer();
    void closeDrawer();
    void reset();
    DrawerSnapshot snapshot() const;
    void touchBegin(int x, int y);
    void touchMove(int x, int y);
    DrawerHit touchEnd(int x, int y);
};
void drawDrawer(Surface surface, const DrawerSnapshot &state);
} // namespace stackchan::expression
