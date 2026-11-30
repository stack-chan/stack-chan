#include "drawer_glyph.hpp"
#include "stackchan/mini_canvas.hpp"
#include "../../sdk/include/stackchan/mod_abi.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <new>
#include <utility>

namespace stackchan::expression {
namespace {
constexpr int width = 320, top = 44, bottom = 240;
struct Sprite {
    uint16_t offset = 0, width = 0, height = 0, transparent = 0;
};
struct Frame {
    std::atomic<unsigned> readers{0};
    sc_mini_canvas header{};
    std::array<sc_mini_draw,128> commands;
};
uint16_t blend(uint16_t dst, uint16_t src, unsigned alpha) {
    const unsigned inv = 255-alpha;
    const unsigned red = ((dst>>11)*inv + (src>>11)*alpha + 127)/255;
    const unsigned green = (((dst>>5)&63)*inv + ((src>>5)&63)*alpha + 127)/255;
    const unsigned blue = ((dst&31)*inv + (src&31)*alpha + 127)/255;
    return uint16_t((red<<11)|(green<<5)|blue);
}
}

struct MiniCanvas::Storage {
    std::atomic<unsigned> owners{1};
    std::array<Frame,3> frames;
    std::array<Sprite,16> sprites{};
    std::array<uint16_t,16384> pixels;
    size_t used = 0;
};

MiniCanvas::MiniCanvas(const MiniCanvas &other) : storage_(other.storage_), frame_(other.frame_) {
    if (storage_) {
        storage_->owners.fetch_add(1,std::memory_order_relaxed);
        if (visible()) storage_->frames[frame_].readers.fetch_add(1,std::memory_order_relaxed);
    }
}
MiniCanvas &MiniCanvas::operator=(MiniCanvas other) {
    std::swap(storage_,other.storage_);
    std::swap(frame_,other.frame_);
    return *this;
}
MiniCanvas::~MiniCanvas() { release(); }
void MiniCanvas::release() {
    if (!storage_) return;
    if (visible()) storage_->frames[frame_].readers.fetch_sub(1,std::memory_order_release);
    if (storage_->owners.fetch_sub(1,std::memory_order_acq_rel)==1) delete storage_;
    storage_ = nullptr;
    frame_ = 3;
}
bool MiniCanvas::reserveStorage() {
    if (!storage_) storage_ = new(std::nothrow) Storage;
    return storage_ != nullptr;
}
bool MiniCanvas::uploadSprite(const void *data, size_t size, uint16_t handle) {
    sc_mini_sprite header{};
    if (!data || size < sizeof(header)) return false;
    std::memcpy(&header,data,sizeof(header));
    if (header.handle!=handle || !handle || header.reserved || header.slot>=16 || !header.width ||
        !header.height || header.width>64 || header.height>64) return false;
    size_t count = size_t(header.width)*header.height;
    if (size!=sizeof(header)+2*count || !reserveStorage()) return false;
    const auto *source = static_cast<const uint8_t *>(data)+sizeof(header);
    Sprite &sprite = storage_->sprites[header.slot];
    if (sprite.width) {
        return sprite.width==header.width && sprite.height==header.height && sprite.transparent==header.transparent &&
               !std::memcmp(source,storage_->pixels.data()+sprite.offset,2*count);
    }
    if (count > storage_->pixels.size()-storage_->used) return false;
    std::memcpy(storage_->pixels.data()+storage_->used,source,count*2);
    sprite = {uint16_t(storage_->used),header.width,header.height,header.transparent};
    storage_->used += count;
    return true;
}
bool MiniCanvas::present(const void *data, size_t size, uint16_t handle) {
    sc_mini_canvas header{};
    if (!data || size < sizeof(header)) return false;
    std::memcpy(&header,data,sizeof(header));
    if (header.handle!=handle || !handle || header.reserved || header.count>128 ||
        size!=sizeof(header)+header.count*sizeof(sc_mini_draw) || !reserveStorage()) return false;
    // The render task keeps its frame until all LCD strips are presented.
    auto &frames=storage_->frames;
    auto spare=std::find_if(frames.begin(),frames.end(),[](const Frame &frame){
        return frame.readers.load(std::memory_order_acquire)==0;
    });
    if (spare==frames.end()) return false;
    std::memcpy(spare->commands.data(),static_cast<const uint8_t *>(data)+sizeof(header),size-sizeof(header));
    for (unsigned i=0;i<header.count;++i) {
        const auto &cmd=spare->commands[i];
        if (!cmd.width || !cmd.height) return false;
        if (cmd.kind==SC_MINI_RECT) continue;
        if (cmd.kind==SC_MINI_GLYPH) {
            if(cmd.sprite<32 || cmd.sprite>126 || (cmd.height!=14 && cmd.height!=28) || cmd.width!=14*(cmd.height/14)) return false;
            continue;
        }
        if (cmd.kind!=SC_MINI_SPRITE || cmd.sprite>=storage_->sprites.size()) return false;
        const auto &sprite=storage_->sprites[cmd.sprite];
        if (sprite.width!=cmd.width || sprite.height!=cmd.height) return false;
    }
    spare->header=header;
    spare->readers.store(1,std::memory_order_relaxed);
    if (visible()) frames[frame_].readers.fetch_sub(1,std::memory_order_release);
    frame_=unsigned(spare-frames.begin());
    return true;
}
void MiniCanvas::draw(Surface s) const {
    if (!visible()) return;
    const auto &frame=storage_->frames[frame_];
    const int left=std::max(0,s.originX), right=std::min(width,s.originX+s.width);
    const int y0=std::max(top,s.originY), y1=std::min(bottom,s.originY+s.height);
    if (left>=right || y0>=y1) return;
    auto row=[&](int y){return s.pixels+(y-s.originY)*s.stride;};
    for (int y=y0;y<y1;++y)
        std::fill_n(row(y)+(left-s.originX),right-left,frame.header.background);
    for (unsigned i=0;i<frame.header.count;++i) {
        const auto &cmd=frame.commands[i];
        int x=std::max<int>(left,cmd.x), end=std::min(right,int(cmd.x)+cmd.width);
        int cy=top+cmd.y;
        int begin=std::max(y0,cy), limit=std::min(y1,cy+cmd.height);
        if (x>=end || begin>=limit) continue;
        if (cmd.kind==SC_MINI_RECT) {
            if (!cmd.sprite) continue;
            for (int y=begin;y<limit;++y) {
                auto *dst=row(y)+(x-s.originX);
                if (cmd.sprite==255) std::fill_n(dst,end-x,cmd.color);
                else for (int j=0;j<end-x;++j) dst[j]=blend(dst[j],cmd.color,cmd.sprite);
            }
        } else if (cmd.kind==SC_MINI_GLYPH) {
            const auto* glyph=font::findGlyph(cmd.sprite);
            if (!glyph) continue;
            const int scale=cmd.height/14;
            for(int y=begin;y<limit;++y) {
                auto bits=font::word(glyph+3+2*((y-cy)/scale));
                auto* dst=row(y);
                for(int j=x;j<end;++j) if(bits & (1u<<((j-cmd.x)/scale))) dst[j-s.originX]=cmd.color;
            }
        } else {
            const auto &sprite=storage_->sprites[cmd.sprite];
            for (int y=begin;y<limit;++y) {
                const auto *src=storage_->pixels.data()+sprite.offset+(y-cy)*sprite.width+(x-cmd.x);
                auto *dst=row(y)+(x-s.originX);
                for (int j=0;j<end-x;++j)
                    if (src[j]!=sprite.transparent) dst[j]=src[j];
            }
        }
    }
}
}
