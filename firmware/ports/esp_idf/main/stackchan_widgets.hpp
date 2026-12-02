#pragma once
#include "stackchan/drawer_model.hpp"
#include <memory>

namespace stackchan::widgets {
using Flush = void (*)(void*, expression::Surface);
class Display {
  public:
    Display();
    ~Display();
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
    bool active() const { return bool(view_); }
    void reset();
    bool draw(expression::DrawerModel&, const expression::DrawerSnapshot&, uint16_t* pixels, size_t bytes,
              bool invalidate, void* output, Flush flush);
    template <class F>
    bool draw(expression::DrawerModel& model, const expression::DrawerSnapshot& screen, uint16_t* buffer,
              size_t bytes, bool force, F& output) {
        return draw(model, screen, buffer, bytes, force, &output,
                    [](void* value, expression::Surface s) { (*static_cast<F*>(value))(s); });
    }
    enum class Drag : uint8_t { begin, move, end };
    uint32_t slide(Drag, int x, int y, bool enabled);
    bool keyboardPointer(bool down, int x, int y, bool enabled, uint16_t& confirm);
    bool deferPasswordSubmit(uint32_t session, uint32_t event);
    uint32_t completedPasswordSubmit() const;
    void acknowledgePasswordSubmit();
    uint16_t button(uint32_t session, int x, int y) const;
    uint16_t buttonPointer(Drag phase, int x, int y, bool enabled);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    const sc_widget* presentedNode(unsigned index) const;
#endif
    void beginScroll(int x, int y);
    int moveScroll(int x, int y);
    uint32_t scrollEvent(int delta) const;
    bool endScroll();
    uint32_t session() const;
    int originY() const;

  private:
    struct Projection;
    std::unique_ptr<Projection> view_;
};
} // namespace stackchan::widgets
