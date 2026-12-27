#pragma once
#include "stackchan/drawer_model.hpp"
#include "stackchan_widget_font.hpp"

namespace stackchan::widgets {
class FaceButtonDisplay {
    uint32_t token_{};
    bool pressed_{};

  public:
    void update(const expression::DrawerSnapshot& menu) {
        token_ = menu.screen == expression::ScreenKind::face ? menu.faceButton.token : 0;
        pressed_ = menu.faceButtonPressed;
    }
    void compose(expression::Surface surface, const sc_face_button& spec) const {
        if (!token_ || token_ != spec.token || spec.y >= surface.originY + surface.height ||
            spec.y + spec.height <= surface.originY)
            return;
        namespace gfx = shapoco::gfx2d;
        gfx::Graphics2D target(gfx::makeSurface(gfx::PixelFormat::RGB565, surface.width, surface.height,
                                                surface.pixels, surface.stride * sizeof(uint16_t)));
        target.fillRect(spec.x - surface.originX, spec.y - surface.originY, spec.width, spec.height,
                        gfx::rgb565ToColor(pressed_ ? spec.pressed : spec.normal));
        drawText(surface, spec.x, spec.y, spec.width, spec.height, spec.label, spec.foreground);
    }
};
} // namespace stackchan::widgets
