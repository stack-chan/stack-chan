#include "stackchan/avatar.hpp"
extern "C" {
#include "avds/avds-render.h"
}
#include <algorithm>
#include <new>

namespace stackchan::expression {
namespace {
int64_t side(int x, int y, int ax, int ay, int bx, int by) {
    return int64_t(bx-ax)*(2*y+1-2*ay) - int64_t(by-ay)*(2*x+1-2*ax);
}

bool contains(const int32_t* c, int x, int y) {
    switch (c[0]) {
    case AVDS_RECT:
        return x>=c[1] && x<c[1]+c[3] && y>=c[2] && y<c[2]+c[4];
    case AVDS_CIRCLE: {
        int64_t dx=2*x+1-2*c[1], dy=2*y+1-2*c[2];
        return dx*dx+dy*dy <= 4LL*c[3]*c[3];
    }
    default: {
        auto a=side(x,y,c[1],c[2],c[3],c[4]), b=side(x,y,c[3],c[4],c[5],c[6]);
        auto d=side(x,y,c[5],c[6],c[1],c[2]);
        return (a || b || d) && ((a>=0 && b>=0 && d>=0) || (a<=0 && b<=0 && d<=0));
    }
    }
}

class AvdsAvatar final : public Avatar {
    AvdsProgram* program_;
    AvdsVM vm_{};
    AvdsRenderFrame frame_{};
public:
    explicit AvdsAvatar(AvdsProgram* program) : program_(program) {}
    ~AvdsAvatar() override { avds_program_delete(program_); }
    bool prepare(Emotion emotion, float left, float right, float mouth, Palette p, FaceMotion m, uint32_t ms) override {
        constexpr int emotions[]{0,3,2,1,5,4,0,0};
        float ctx[AVDS_CONTEXT]{320,240,1,float(ms),m.breathOffset/6.f,std::min(left,right),
            std::clamp((m.left.x+m.right.x)*.5f,-1.f,1.f),std::clamp((m.left.y+m.right.y)*.5f,-1.f,1.f),
            mouth,float(emotions[unsigned(emotion)]),float(p.primary),float(p.secondary),
            65504,0,65535,8,0,0,0,0,0,0,50,90,4,60,1,0,10,0,0,mouth};
        return avds_run(&vm_,program_,ctx,50000,AVDS_COMMANDS)==AVDS_OK &&
            avds_render_prepare(vm_.commands,vm_.count,320,240,&frame_)==AVDS_OK;
    }
    void draw(Surface s) const override {
        for (unsigned i=0;i<frame_.count;++i) {
            const auto& prim=frame_.primitives[i];
            const auto& c=vm_.commands[prim.command];
            const auto r=prim.bounds;
            int x0=std::max<int>(s.originX,r.x), x1=std::min<int>(s.originX+s.width,r.x+r.w);
            int y0=std::max<int>(s.originY,r.y), y1=std::min<int>(s.originY+s.height,r.y+r.h);
            if (x1<=x0) continue;
            for (int y=y0;y<y1;++y) {
                auto row=s.pixels+(y-s.originY)*s.stride;
                for (int x=x0;x<x1;++x) if (contains(c,x,y)) row[x-s.originX]=uint16_t(c[7]);
            }
        }
    }
};
}
std::shared_ptr<Avatar> loadAvds(const void* bytes,size_t length) {
    AvdsError error;
    auto* program=avds_program_create(bytes,length,&error);
    if (!program) return {};
    auto* avatar=new(std::nothrow) AvdsAvatar(program);
    if (!avatar) { avds_program_delete(program); return {}; }
    return std::shared_ptr<Avatar>(avatar);
}
}
