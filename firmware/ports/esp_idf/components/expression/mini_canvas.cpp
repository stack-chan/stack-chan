#include "stackchan/mini_canvas.hpp"
#include "drawer_glyph.hpp"
#include "stackchan/mod_abi.h"
#include "../../../../runtime/scene3d_retained.hpp"
#ifdef STACKCHAN_SHAPOGFX_UI
#include <shapoco/gfx3d/gfx3d.hpp>
#include "scene_layer.hpp"
#include <cstdlib>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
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

#ifdef STACKCHAN_SHAPOGFX_UI
#ifdef STACKCHAN_SCENE3D_FIXTURE
// PC-only scheduling points. Production rendering has no callback into the guest.
void interruptSceneRender(bool afterBands);
#endif
struct MiniCanvas::SceneStorage {
    const int viewportTop;
    const int viewportHeight;
    struct Image {
        std::atomic<unsigned> readers{0};
        uint16_t* pixels{};
    };
    std::atomic<unsigned> owners{1};
    std::array<Image,3> images;
    alignas(8) std::array<uint8_t,128*1024> arena;
    layers::Scratch scratch;
    shapoco::gfx3d::Graphics3D renderer;
    explicit SceneStorage(int y):viewportTop(y),viewportHeight(bottom-y) {
        auto* pixels=reinterpret_cast<uint16_t*>(this+1);
        for(auto& image:images){image.pixels=pixels;pixels+=width*viewportHeight;}
        auto cfg=shapoco::gfx3d::defaultConfig(width,viewportHeight,arena.data(),arena.size());
        cfg.spanCapacity=256;
        renderer.init(cfg);
    }
    static SceneStorage* allocate(int y) {
        if(y!=0 && y!=top)return nullptr;
        const size_t bytes=sizeof(SceneStorage)+3*width*(bottom-y)*sizeof(uint16_t);
#ifdef ESP_PLATFORM
        void* memory=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        void* memory=std::malloc(bytes);
#endif
        return memory ? new(memory) SceneStorage(y) : nullptr;
    }
    static void destroy(SceneStorage* storage) {
        storage->~SceneStorage();
        std::free(storage);
    }
    bool render(Image& image,const void* data) {
        namespace gfx=shapoco::gfx3d;
        sc_scene3d h{};
        std::memcpy(&h,data,sizeof(h));
        const auto rgb=[](uint16_t c)->gfx::colorf {
            return {float((c>>11)&31)/31.f,float((c>>5)&63)/63.f,float(c&31)/31.f,1.f};
        };
        const auto vector=[](sc_point p)->gfx::vec3f { return {p.x,p.y,p.z}; };
        if(!renderer.isInitialized()) return false;
        renderer.beginScene();
        renderer.setClearColor(rgb(h.background));
        renderer.disableParallelLight();
        renderer.enableEnvironmentLight({1,1,1,1});
        renderer.setPerspectiveProjection(h.fov_degrees*.017453292519943295f,float(width)/viewportHeight,.25f,256.f);
        renderer.loadIdentity();
        renderer.lookAt(vector(h.eye),vector(h.target));
        const auto* bytes=static_cast<const uint8_t*>(data)+sizeof(h);
        for(unsigned i=0;i<h.count;++i) {
            sc_scene3d_triangle triangle{};
            std::memcpy(&triangle,bytes+i*sizeof(triangle),sizeof(triangle));
            gfx::Vertex v[3]{};
            v[0].position=vector(triangle.a); v[1].position=vector(triangle.b); v[2].position=vector(triangle.c);
            for(auto& vertex:v) vertex.normal={0,0,1};
            gfx::VertexBuffer vb{3,v};
            constexpr uint16_t indices[]{0,1,2};
            gfx::Material material{};
            material.diffuse=material.ambient=rgb(triangle.color);
            material.flags=gfx::MaterialFlags::DOUBLE_SIDED;
            renderer.putPrimitive({gfx::PrimitiveType::TRIANGLES,0,3,&vb,indices,&material});
        }
        renderer.endScene();
        renderer.beginRender();
        auto surface=shapoco::gfx2d::makeSurface(shapoco::gfx2d::PixelFormat::RGB565,width,viewportHeight,image.pixels);
        renderer.render(0,0,width,viewportHeight,surface);
        renderer.endRender();
        const auto stats=renderer.getStats();
        return !stats.triDropped && !stats.spanDropped && !stats.badIndices;
    }
    using Clock = std::chrono::steady_clock;
    using Vec = shapoco::gfx3d::vec3f;
    static Vec transform(Vec p,const sc_scene3d_pose& pose,unsigned node,float delay) {
        for (;;) {
            const auto& n = pose.nodes[node];
            const Vec axis{n.x,n.y,n.z};
            const auto twice = shapoco::gfx3d::cross(axis,p)*2.f;
            p = p + twice*n.w + shapoco::gfx3d::cross(axis,twice);
            p = p + Vec{n.translation.x-delay*n.velocity.x,n.translation.y-delay*n.velocity.y,
                        n.translation.z-delay*n.velocity.z};
            if (!n.parent) return p;
            node = n.parent-1;
        }
    }
    int32_t renderRetained(Image& image,const sc_scene3d_v2_frame& h,const scene3d::RetainedMesh& mesh,
                        const sc_scene3d_pose* pose,const uint8_t* layer,unsigned count) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(40);
        const int bands = pose && pose->delay_ms ? pose->bands : 1;
        for (int band=0; band<bands; ++band) {
            const float delay = bands==1 ? 0.f : pose->delay_ms*.001f*band/(bands-1);
            const auto status=renderBand(image,h,mesh,pose,delay,band*viewportHeight/bands,
                            (band+1)*viewportHeight/bands,deadline);
            if (status!=SC_OK) return status;
        }
#ifdef STACKCHAN_SCENE3D_FIXTURE
        interruptSceneRender(true);
#endif
        if (count) return layers::render(scratch,image.pixels,viewportHeight,layer,count,deadline);
        return SC_OK;
    }
    int32_t renderBand(Image& image,const sc_scene3d_v2_frame& h,const scene3d::RetainedMesh& mesh,
                    const sc_scene3d_pose* pose,float delay,int start,int end,Clock::time_point deadline) {
        namespace gfx=shapoco::gfx3d;
        const auto rgb=[](uint16_t c)->gfx::colorf {
            return {float((c>>11)&31)/31.f,float((c>>5)&63)/63.f,float(c&31)/31.f,1.f};
        };
        const auto vector=[](sc_scene3d_v2_vertex p)->gfx::vec3f { return {p.x,p.y,p.z}; };
        if(!renderer.isInitialized()) return SC_LIMIT;
        renderer.beginScene();
        renderer.setClearColor(rgb(h.background));
        renderer.disableParallelLight();
        renderer.enableEnvironmentLight(rgb(pose ? pose->ambient : 0xffff));
        if (pose && pose->diffuse)
            renderer.enableParallelLight(gfx::normalize(vector(pose->light_direction)),rgb(pose->diffuse));
        if (pose && pose->ortho_half_height) {
            const auto y = pose->ortho_half_height;
            const auto x = y*width/viewportHeight;
            renderer.setOrthographicProjection(-x,x,-y,y,.25f,256.f);
        } else renderer.setPerspectiveProjection(h.fov_degrees*.017453292519943295f,float(width)/viewportHeight,.25f,256.f);
        renderer.loadIdentity();
        renderer.lookAt(vector(h.eye),vector(h.target));
        unsigned node = 0, next = pose ? pose->nodes[0].triangle_count : 0;
        for(uint32_t i=0;i<mesh.triangleCount;++i) {
            if ((i & 15u)==0 && Clock::now()>=deadline) {
                renderer.endScene();
                return SC_BUSY;
            }
            const auto t=mesh.triangle(i);
            gfx::Vertex v[3]{};
            v[0].position=vector(mesh.vertex(t.a));v[1].position=vector(mesh.vertex(t.b));v[2].position=vector(mesh.vertex(t.c));
            auto color = rgb(t.color);
            if (pose) {
                while (i>=next) next += pose->nodes[++node].triangle_count;
                for (auto& vertex:v) vertex.position = transform(vertex.position,*pose,node,delay);
                const auto normal = gfx::cross(v[1].position-v[0].position,v[2].position-v[0].position);
                if (gfx::dot(normal,normal)<1e-12f) continue;
                const auto unit = gfx::normalize(normal);
                for (auto& vertex:v) vertex.normal = unit;
                const auto tint = rgb(pose->nodes[node].tint);
                color.r *= tint.r;
                color.g *= tint.g;
                color.b *= tint.b;
            } else {
                for (auto& vertex:v) vertex.normal={0,0,1};
            }
            gfx::VertexBuffer vb{3,v};
            constexpr uint16_t indices[]{0,1,2};
            gfx::Material material{};
            material.diffuse=material.ambient=color;
            material.flags=gfx::MaterialFlags::DOUBLE_SIDED;
            renderer.putPrimitive({gfx::PrimitiveType::TRIANGLES,0,3,&vb,indices,&material});
        }
        renderer.endScene();
        renderer.beginRender();
        auto surface=shapoco::gfx2d::makeSurface(shapoco::gfx2d::PixelFormat::RGB565,width,viewportHeight,image.pixels);
        for (int y=start; y<end; y+=16) {
            if (Clock::now()>=deadline) {
                renderer.endRender();
                return SC_BUSY;
            }
            renderer.render(0,y,width,std::min(16,end-y),surface,0,y);
#ifdef STACKCHAN_SCENE3D_FIXTURE
            if (y == start) interruptSceneRender(false);
#endif
        }
        renderer.endRender();
        const auto stats=renderer.getStats();
        if (stats.triDropped || stats.spanDropped || stats.badIndices ||
            stats.nodesDropped || stats.shadersDropped) return SC_LIMIT;
        return Clock::now()<deadline ? SC_OK : SC_BUSY;
    }
};
#endif

MiniCanvas::MiniCanvas(const MiniCanvas &other) : storage_(other.storage_), frame_(other.frame_),
    sceneStorage_(other.sceneStorage_),sceneFrame_(other.sceneFrame_) {
#ifdef STACKCHAN_SHAPOGFX_UI
    if (sceneStorage_) {
        sceneStorage_->owners.fetch_add(1,std::memory_order_relaxed);
        if(sceneFrame_<3) sceneStorage_->images[sceneFrame_].readers.fetch_add(1,std::memory_order_relaxed);
    }
#endif
    if (storage_) {
        storage_->owners.fetch_add(1,std::memory_order_relaxed);
        if (frame_<3) storage_->frames[frame_].readers.fetch_add(1,std::memory_order_relaxed);
    }
}
MiniCanvas &MiniCanvas::operator=(MiniCanvas other) {
    std::swap(storage_,other.storage_);
    std::swap(frame_,other.frame_);
    std::swap(sceneStorage_,other.sceneStorage_);
    std::swap(sceneFrame_,other.sceneFrame_);
    return *this;
}
MiniCanvas::~MiniCanvas() { releaseScene(); release(); }
void MiniCanvas::release() {
    if (!storage_) return;
    if (frame_<3) storage_->frames[frame_].readers.fetch_sub(1,std::memory_order_release);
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
    if (frame_<3) frames[frame_].readers.fetch_sub(1,std::memory_order_release);
    frame_=unsigned(spare-frames.begin());
    releaseScene();
    return true;
}
void MiniCanvas::releaseScene() {
#ifdef STACKCHAN_SHAPOGFX_UI
    if (sceneStorage_) {
        if(sceneFrame_<3) sceneStorage_->images[sceneFrame_].readers.fetch_sub(1,std::memory_order_release);
        if(sceneStorage_->owners.fetch_sub(1,std::memory_order_acq_rel)==1) SceneStorage::destroy(sceneStorage_);
    }
#endif
    sceneStorage_=nullptr;
    sceneFrame_=3;
}
int32_t MiniCanvas::presentScene(const void* data) {
#ifdef STACKCHAN_SHAPOGFX_UI
    if(!sceneStorage_) sceneStorage_=SceneStorage::allocate(top);
    if(!sceneStorage_) return SC_LIMIT;
    auto& images=sceneStorage_->images;
    auto spare=std::find_if(images.begin(),images.end(),[](const auto& image) {
        return image.readers.load(std::memory_order_acquire)==0;
    });
    if(spare==images.end()) return SC_BUSY;
    if(!sceneStorage_->render(*spare,data)) return SC_LIMIT;
    spare->readers.store(1,std::memory_order_relaxed);
    if(sceneFrame_<3) images[sceneFrame_].readers.fetch_sub(1,std::memory_order_release);
    sceneFrame_=unsigned(spare-images.begin());
    if(frame_<3) {
        storage_->frames[frame_].readers.fetch_sub(1,std::memory_order_release);
        frame_=3;
    }
    return SC_OK;
#else
    return SC_UNAVAILABLE;
#endif
}
int32_t MiniCanvas::presentRetained(const sc_scene3d_v2_frame& frame,const scene3d::RetainedMesh& mesh,int viewportTop,const sc_scene3d_pose* pose,const uint8_t* layer,unsigned count) {
#ifdef STACKCHAN_SHAPOGFX_UI
    if(sceneStorage_ && sceneStorage_->viewportTop!=viewportTop)releaseScene();
    if(!sceneStorage_)sceneStorage_=SceneStorage::allocate(viewportTop);
    if(!sceneStorage_)return SC_LIMIT;
    auto& images=sceneStorage_->images;
    auto spare=std::find_if(images.begin(),images.end(),[](const auto& image){return image.readers.load(std::memory_order_acquire)==0;});
    if(spare==images.end())return SC_BUSY;
    const auto status=sceneStorage_->renderRetained(*spare,frame,mesh,pose,layer,count);
    if(status!=SC_OK)return status;
    spare->readers.store(1,std::memory_order_relaxed);
    if(sceneFrame_<3)images[sceneFrame_].readers.fetch_sub(1,std::memory_order_release);
    sceneFrame_=unsigned(spare-images.begin());
    if(frame_<3){storage_->frames[frame_].readers.fetch_sub(1,std::memory_order_release);frame_=3;}
    return SC_OK;
#else
    return SC_UNAVAILABLE;
#endif
}
void MiniCanvas::drawScene(Surface s) const {
#ifdef STACKCHAN_SHAPOGFX_UI
    const auto& image=sceneStorage_->images[sceneFrame_];
    const int left=std::max(0,s.originX),right=std::min(width,s.originX+s.width);
    const int y0=std::max(sceneStorage_->viewportTop,s.originY),y1=std::min(bottom,s.originY+s.height);
    if(left>=right || y0>=y1) return;
    for(int y=y0;y<y1;++y) {
        auto* dst=s.pixels+(y-s.originY)*s.stride+left-s.originX;
        const auto* src=image.pixels+(y-sceneStorage_->viewportTop)*width+left;
        std::copy_n(src,right-left,dst);
    }
#endif
}
void MiniCanvas::draw(Surface s) const {
    if(sceneFrame_<3) { drawScene(s); return; }
    if (frame_>=3) return;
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
            const auto* glyph = font::noto(cmd.sprite);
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
