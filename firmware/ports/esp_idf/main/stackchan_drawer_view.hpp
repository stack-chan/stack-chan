#pragma once
#include "stackchan/drawer_model.hpp"
#include "stackchan_lvgl.hpp"
#include <array>

namespace stackchan::widgets {
class DrawerView {
  public:
    ~DrawerView();
    bool update(const expression::DrawerSnapshot& state);
    void compose(expression::Surface band, const expression::DrawerSnapshot& state) const;

  private:
    struct Row {
        lv_obj_t* box{};
        lv_obj_t* title{};
        lv_obj_t* value{};
        lv_obj_t* swatch{};
        bool mount(lv_obj_t* parent);
        bool update(int y, int size, const char* label, const char* detail, bool selected, bool choice,
                    int inset, int swatchColor);
        bool hide();
    };

    bool mount();
    void reset();

    graphics::LvglLease runtime_;
    lv_display_t* display_{};
    uint16_t* pixels_{};
    lv_obj_t* list_{};
    lv_obj_t* heading_{};
    lv_obj_t* headingTitle_{};
    std::array<Row, 7> rows_{};
};
} // namespace stackchan::widgets
