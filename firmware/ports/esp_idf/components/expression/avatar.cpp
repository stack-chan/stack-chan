#include "stackchan/avatar.hpp"
extern "C" {
#include "avds-raster.h"
#include "avds-render.h"
}
#include <algorithm>
#include <cstddef>
#include <new>

namespace stackchan::expression {
namespace {
class AvdsAvatar final : public Avatar {
    AvdsProgram* program_;
    AvdsVM vm_{};
    AvdsRenderFrame frame_{};
    AvdsShape shapes_[AVDS_OUTLINES]{};
    alignas(std::max_align_t) uint8_t pool_[AVDS_RASTER_POOL_BYTES]{};
    FT_Raster raster_;

  public:
    explicit AvdsAvatar(AvdsProgram* program) : program_(program), raster_(avds_raster_open(pool_)) {}
    ~AvdsAvatar() override {
        avds_raster_close(raster_);
        avds_program_delete(program_);
    }
    bool prepare(Emotion emotion, float left, float right, float mouth, Palette p, FaceMotion m, uint32_t ms) override {
        constexpr int emotions[]{0,3,2,1,5,4,0,0};
        float ctx[AVDS_CONTEXT]{320,240,1,float(ms),m.breathOffset/6.f,std::min(left,right),
            std::clamp((m.left.x+m.right.x)*.5f,-1.f,1.f),std::clamp((m.left.y+m.right.y)*.5f,-1.f,1.f),
            mouth,float(emotions[unsigned(emotion)]),float(p.primary),float(p.secondary),
            65504,0,65535,8,0,0,0,0,0,0,50,90,4,60,1,0,10,0,0,mouth};
        if (avds_run(&vm_, program_, ctx, 50000, AVDS_COMMANDS) != AVDS_OK ||
            avds_render_prepare(vm_.commands, vm_.count, 320, 240, &frame_) != AVDS_OK)
            return false;
        for (unsigned i = 0; i < frame_.count; ++i)
            avds_shape_prepare(&shapes_[i], vm_.commands[frame_.primitives[i].command]);
        return true;
    }
    void draw(Surface s) const override {
        for (unsigned i=0;i<frame_.count;++i) {
            const auto& prim=frame_.primitives[i];
            const auto& c=vm_.commands[prim.command];
            const auto r=prim.bounds;
            int x0=std::max<int>(s.originX,r.x), x1=std::min<int>(s.originX+s.width,r.x+r.w);
            int y0=std::max<int>(s.originY,r.y), y1=std::min<int>(s.originY+s.height,r.y+r.h);
            if (x1 <= x0 || y1 <= y0)
                continue;
            const auto& shape = shapes_[i];
            auto* dst = s.pixels + (y0 - s.originY) * s.stride + x0 - s.originX;
            avds_raster_shape(raster_, {dst, x0, y0, x1 - x0, y1 - y0, s.stride}, shape.points, shape.tags,
                              shape.count, uint16_t(c[7]));
        }
    }
};
} // namespace
std::shared_ptr<Avatar> loadAvds(const void* bytes,size_t length) {
    AvdsError error;
    auto* program=avds_program_create(bytes,length,&error);
    if (!program) return {};
    auto* avatar=new(std::nothrow) AvdsAvatar(program);
    if (!avatar) { avds_program_delete(program); return {}; }
    return std::shared_ptr<Avatar>(avatar);
}
}
