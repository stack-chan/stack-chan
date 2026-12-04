#pragma once
#include "stackchan/drawer_model.hpp"
#include "stackchan_lvgl.hpp"
#include <array>

namespace stackchan::widgets {
class DrawerView {
  public:
    struct DirtyRows {
        int first, end;
        explicit operator bool() const { return first < end; }
    };
    ~DrawerView();
    bool update(const expression::DrawerSnapshot& state);
    bool accepts(const expression::DrawerSnapshot& state, int x, int y) const;
    bool current(const expression::DrawerModel& model) const;
    expression::DrawerHit pointer(expression::DrawerModel& model, bool down, int x, int y);
    int scroll() const;
    DirtyRows refresh(const expression::DrawerSnapshot& state);
    DirtyRows dirtyRows() const { return dirty_; }
    void compose(expression::Surface band, const expression::DrawerSnapshot& state) const;

  private:
    struct Row {
        lv_obj_t* box{};
        lv_obj_t* title{};
        lv_obj_t* value{};
        lv_obj_t* swatch{};
        bool mount(lv_obj_t* parent);
        void update(int size, const char* label, const char* detail, bool selected, bool choice, int inset,
                    int swatchColor);
    };

    bool mount();
    void reset();
    void projectRows(const expression::DrawerSnapshot& state);
    static void readPointer(lv_indev_t* pointer, lv_indev_data_t* data);
    static void clicked(lv_event_t* event);

    graphics::LvglLease runtime_;
    lv_display_t* display_{};
    lv_indev_t* pointer_{};
    uint16_t* pixels_{};
    lv_obj_t* list_{};
    lv_obj_t* heading_{};
    lv_obj_t* headingTitle_{};
    std::array<lv_obj_t*, SC_DRAWER_OPTION_LIMIT> targets_{};
    std::array<Row, 7> rows_{};
    unsigned rowCount_{};
    uint32_t revision_{};
    bool submenu_{};
    DirtyRows dirty_{};
    lv_indev_data_t sample_{};
    int clickedRow_ = -1;
};
} // namespace stackchan::widgets
