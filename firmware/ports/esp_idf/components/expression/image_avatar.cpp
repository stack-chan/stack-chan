#include "stackchan/avatar.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace stackchan::expression {
namespace {
uint16_t u16(const uint8_t* p) { return p[0] | (uint16_t(p[1])<<8); }
uint32_t u32(const uint8_t* p) { return u16(p) | (uint32_t(u16(p+2))<<16); }
bool fits(size_t pos,size_t bytes,size_t size) { return pos<=size && bytes<=size-pos; }

bool valid(const uint8_t* b,size_t size) {
    if (size<20 || memcmp(b,"IAP1",4)) return false;
    auto expr=u16(b+8), sheets=u16(b+10);
    if (!u16(b+4) || !u16(b+6) || u16(b+4)>1024 || u16(b+6)>1024 ||
        !expr || expr>64 || !sheets || sheets>128) return false;
    for (int i=0;i<8;++i) if (b[12+i]>=expr) return false;
    unsigned descriptors=20+36*expr, start=descriptors+10*sheets;
    if (start>size) return false;
    for (unsigned i=20;i<descriptors;i+=6) if (u16(b+i+4)>=sheets) return false;
    for (int i=0;i<sheets;++i) {
        const auto* s=b+descriptors+i*10;
        unsigned w=u16(s), h=u16(s+2), n=u16(s+4), table=u32(s+6);
        if (!w || !h || !n || w>1024 || h>1024 || n>64 || table!=start) return false;
        auto rows=h*n, bytes=(rows+1)*4;
        if (!fits(table,bytes,size) || u32(b+table)!=table+bytes) return false;
        for (unsigned y=0;y<rows;++y) {
            unsigned first=u32(b+table+y*4), end=u32(b+table+(y+1)*4), width=0;
            if (end<first || end>size || (end-first)%5) return false;
            for (unsigned d=first;d<end;d+=5) {
                auto run=u16(b+d);
                if (!run || width+run>w) return false;
                width+=run;
            }
            if (width!=w) return false;
        }
        start=u32(b+table+rows*4);
    }
    return start==size;
}

uint16_t blend(uint16_t a,uint16_t b,unsigned alpha) {
    unsigned r=(((a>>11)*(255-alpha)+(b>>11)*alpha+127)/255);
    unsigned g=((((a>>5)&63)*(255-alpha)+((b>>5)&63)*alpha+127)/255);
    unsigned blue=(((a&31)*(255-alpha)+(b&31)*alpha+127)/255);
    return (r<<11)|(g<<5)|blue;
}

class ImageAvatar final : public Avatar {
    std::unique_ptr<uint8_t[]> data_;
    struct Layer { int x,y,w,h; const uint8_t* rows; };
    Layer layers_[6]{};
public:
    explicit ImageAvatar(std::unique_ptr<uint8_t[]> data):data_(std::move(data)) {}
    bool prepare(Emotion emotion,float left,float right,float mouth,Palette,FaceMotion motion,uint32_t) override {
        const auto* b=data_.get();
        auto* parts=b+20+36*b[12+unsigned(emotion)];
        auto* sheets=b+20+36*u16(b+8);
        float ratios[]{0,0,0,left,right,mouth};
        for (int i=0;i<6;++i) {
            auto* p=parts+i*6;
            auto* sheet=sheets+10*u16(p+4);
            int h=u16(sheet+2), f=std::lround(std::clamp(ratios[i],0.f,1.f)*(u16(sheet+4)-1));
            layers_[i]={(320-int(u16(b+4)))/2+int16_t(u16(p)),(240-int(u16(b+6)))/2+int16_t(u16(p+2))+motion.breathOffset,
                        u16(sheet),h,b+u32(sheet+6)+f*h*4};
        }
        return true;
    }
    void draw(Surface s) const override {
        auto* b=data_.get();
        for (auto& l:layers_) {
            if (l.x+l.w<=s.originX || l.x>=s.originX+s.width) continue;
            for (int y=std::max(s.originY,l.y);y<std::min(s.originY+s.height,l.y+l.h);++y) {
                int x=l.x;
                auto* row=s.pixels+(y-s.originY)*s.stride;
                auto* off=l.rows+(y-l.y)*4;
                for (unsigned k=u32(off),end=u32(off+4);k<end;k+=5) {
                    int stop=x+u16(b+k);
                    int first=std::max(x,s.originX), last=std::min(stop,s.originX+s.width);
                    if (b[k+4] && first<last) {
                        uint16_t color=u16(b+k+2);
                        if (b[k+4]==255) std::fill(row+(first-s.originX),row+(last-s.originX),color);
                        else for (int j=first;j<last;++j) row[j-s.originX]=blend(row[j-s.originX],color,b[k+4]);
                    }
                    x=stop;
                }
            }
        }
    }
};
}
std::shared_ptr<Avatar> loadImageAvatar(const void* bytes,size_t length) {
    if (!bytes || length>256*1024 || !valid(static_cast<const uint8_t*>(bytes),length)) return {};
    std::unique_ptr<uint8_t[]> owned(new(std::nothrow) uint8_t[length]);
    if (!owned) return {};
    memcpy(owned.get(),bytes,length);
    return std::shared_ptr<Avatar>(new(std::nothrow) ImageAvatar(std::move(owned)));
}
}
