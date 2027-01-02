#include "scene3d_runtime.hpp"
#include "child_module.hpp"
#include "face_snapshot.hpp"
#include "avatar3d/gestures.hpp"
#include "mod_slots.hpp"
#include "stackchan/drawer_model.hpp"
#include <array>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

using namespace stackchan;
using Pixels=std::array<uint16_t,320*240>;
using Bytes=std::vector<uint8_t>;
enum class Interruption { none, hide, roundTrip, slowBand, slowLayer };
static Interruption pending;
static expression::DrawerModel* targetDrawer;
static sc_mini_app_view interruptView;

namespace stackchan::expression {
void interruptSceneRender(bool afterBands) {
    if (pending == Interruption::none || afterBands != (pending == Interruption::slowLayer))
        return;
    const auto action = pending;
    pending = Interruption::none;
    if (action == Interruption::slowBand || action == Interruption::slowLayer) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return;
    }
    interruptView = {};
    assert(targetDrawer->setMain(interruptView));
    if (action == Interruption::roundTrip) targetDrawer->closeMain(interruptView.handle);
}
}

struct Fixture {
    expression::DrawerModel drawer;
    scene3d::RetainedRuntime retained;
    mod_loader::Module mod;
    unsigned frames{};
    uint32_t lastOp{},delay{};
    uint64_t peak{};
    bool closing{};
    unsigned faceCalls{};
    int32_t lastPresent=SC_INVALID;
    static int32_t dispatch(void* state,uint32_t op,uint8_t* data,uint32_t size) {
        auto& f=*static_cast<Fixture*>(state);
        f.lastOp=op;
        if (op==SC_EMOTION || op==SC_FACE_GAZE || op==SC_EYE || op==SC_MOUTH || op==SC_COLOR) {
            auto matches = [&](const auto& value) {
                return size==sizeof(value) && std::memcmp(data,&value,size)==0;
            };
            switch (op) {
            case SC_EMOTION: assert(matches(uint32_t(Emotion::happy))); break;
            case SC_FACE_GAZE: assert(matches(sc_gaze{0,.25f,-.5f})); break;
            case SC_EYE: assert(matches(sc_eye{1,.75f})); break;
            case SC_MOUTH: assert(matches(.5f)); break;
            case SC_COLOR: assert(matches(sc_color{0,12,34,56})); break;
            }
            ++f.faceCalls;
            return SC_OK;
        }
        if (op==SC_SCHEDULE && size==sizeof(uint32_t)) {std::memcpy(&f.delay,data,4);return SC_OK;}
        if(op>=SC_SCENE3D_CAPS && op<=SC_MAIN_SCENE3D_COMPOSE){
            auto rc=f.retained.call(f.drawer,op,data,size,f.closing);
            if(op==SC_MAIN_SCENE3D_V2 || op==SC_MAIN_SCENE3D_POSE || op==SC_MAIN_SCENE3D_COMPOSE) {
                f.lastPresent=rc;
                if(rc==SC_OK) ++f.frames;
            }
            return rc;
        }
        if ((op==SC_MAIN_SCENE3D || op==SC_MAIN_CANVAS) && size>4) {
            uint32_t session{};
            std::memcpy(&session,data,4);
            if (op==SC_MAIN_SCENE3D) return f.drawer.setMainScene3D(session,data+4,size-4);
            return f.drawer.setMainCanvas(session,false,data+4,size-4) ? SC_OK : SC_INVALID;
        }
        if(op==SC_MAIN_OPEN && size==sizeof(sc_mini_app_view)){
            sc_mini_app_view view{};std::memcpy(&view,data,size);
            if(!f.drawer.setMain(view))return SC_INVALID;
            f.retained.sync(f.drawer);std::memcpy(data,&view,size);return SC_OK;
        }
        if(op==SC_MAIN_CURRENT && size==sizeof(uint32_t)){
            auto v=f.drawer.currentMain();std::memcpy(data,&v,size);return SC_OK;
        }
        if(op==SC_MAIN_CLOSE && size==sizeof(uint32_t)){
            uint32_t v{};std::memcpy(&v,data,size);f.drawer.closeMain(v);f.retained.sync(f.drawer);return SC_OK;
        }
        return SC_UNAVAILABLE;
    }
    template<class T> int32_t call(uint32_t op,T& value){
        return dispatch(this,op,reinterpret_cast<uint8_t*>(&value),sizeof(value));
    }
    void event(uint32_t event){
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        unsigned parts=0;
        do {
            delay=0;
            ++parts;
            assert(parts<=6);
            if(!mod.event(event)) {
                std::cerr<<"stage "<<parts<<" wasm event failed "<<event<<": "<<mod.error()
                         <<" last op="<<lastOp<<" frames="<<frames<<" gas="<<mod.consumedGas()<<"\n";
                std::abort();
            }
            peak=std::max(peak,mod.consumedGas());
            if(delay==1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while(event==SC_TIMER && delay==1);
    }
};
bool readSlot(const void* handle,size_t offset,uint8_t* data,size_t length){
    const auto& src=*static_cast<const Bytes*>(handle);
    if(offset>src.size()||length>src.size()-offset)return false;
    std::memcpy(data,src.data()+offset,length);return true;
}
uint32_t crc(const uint8_t* bytes,size_t length){
    uint32_t v=0xffffffffu;while(length--){v^=*bytes++;for(unsigned k=0;k<8;++k)v=v&1?(v>>1)^0xedb88320u:v>>1;}return ~v;
}
Pixels draw(const expression::MiniCanvas& canvas){
    Pixels p;p.fill(0x1234);canvas.draw({p.data(),320,240,320});return p;
}
void ppm(const char* name,const Pixels& pixels){
    std::ofstream out(name,std::ios::binary);out<<"P6\n320 240\n255\n";
    for(auto p:pixels){char rgb[]{char(((p>>11)&31)*255/31),char(((p>>5)&63)*255/63),char((p&31)*255/31)};out.write(rgb,3);}
}
#ifdef NDEBUG
#error Fixture requires assertions
#endif
std::vector<Pixels> run(Bytes& archive,unsigned slot,bool capture){
    Fixture f;mod_loader::SlotReader slots[2]{};slots[slot]={&archive,archive.size(),readSlot};
    mod_loader::BootReport report{};
    assert(mod_loader::loadSlots(f.mod,Fixture::dispatch,&f,nullptr,&report,slots,crc)==mod_loader::Installed::loaded);
    assert(report.preferredSlot==slot);
    f.event(SC_CONTEXT_CREATED);
    assert(f.faceCalls==5);
    auto first=f.drawer.snapshot();
    assert(first.faceSceneToken && first.faceSceneCanvas.visible() && first.screen==expression::ScreenKind::face);
    sc_face_button button{};
    button.width=button.height=16;
    button.label[0]='A';
    assert(f.drawer.addFaceButton(button)==SC_OK);
    assert(f.drawer.removeFaceButton(button.token));
    f.drawer.finishFaceRecovery();
    assert(f.drawer.snapshot().faceSceneToken==first.faceSceneToken);
    const auto initial=draw(first.faceSceneCanvas);
    assert(initial[0]!=0x1234 && initial.back()!=0x1234);
    assert(std::any_of(initial.begin(),initial.end(),[&](auto p){return p!=initial.front();}));
    if(capture)ppm("first.ppm",initial);
    // A malformed staged transaction cannot replace the old committed canvas.
    sc_scene3d_mesh_open open{SC_SCENE3D_FACE,first.faceSceneToken,0,3,1};
    assert(f.call(SC_SCENE3D_MESH_OPEN,open)==SC_OK);
    struct Packet {sc_scene3d_mesh_write header;sc_scene3d_v2_vertex v[3];sc_scene3d_v2_triangle t;} bad{
        {{open.role,open.token,open.revision},0},{{-1,-1,0},{1,-1,0},{0,1,0}},{0,1,9,0xffff}};
    bad.header.offset=UINT32_MAX;
    assert(f.call(SC_SCENE3D_MESH_WRITE,bad)==SC_INVALID);
    bad.header.offset=0;
    assert(f.call(SC_SCENE3D_MESH_COMMIT,bad.header.mesh)==SC_INVALID);
    assert(f.call(SC_SCENE3D_MESH_WRITE,bad)==SC_OK);
    assert(f.call(SC_SCENE3D_MESH_WRITE,bad)==SC_INVALID);
    assert(f.call(SC_SCENE3D_MESH_COMMIT,bad.header.mesh)==SC_INVALID);
    open.revision=0;
    open.vertex_count=UINT32_MAX;
    assert(f.call(SC_SCENE3D_MESH_OPEN,open)==SC_INVALID);
    open.vertex_count=3;
    assert(f.call(SC_SCENE3D_MESH_OPEN,open)==SC_OK);
    bad.header.mesh.revision=open.revision;
    bad.t.c=2;
    bad.v[0].x=std::numeric_limits<float>::quiet_NaN();
    assert(f.call(SC_SCENE3D_MESH_WRITE,bad)==SC_OK);
    assert(f.call(SC_SCENE3D_MESH_COMMIT,bad.header.mesh)==SC_INVALID);
    assert(draw(f.drawer.snapshot().faceSceneCanvas)==initial);
    f.event(SC_TIMER);
    auto moved=f.drawer.snapshot();auto updated=draw(moved.faceSceneCanvas);
    assert(updated!=initial && draw(first.faceSceneCanvas)==initial);
    if(capture)ppm("updated.ppm",updated);
    f.event(SC_TIMER);
    auto app=f.drawer.snapshot();assert(app.mainSession && app.retainedMain && app.canvas.visible());
    auto foreground=draw(app.canvas);assert(foreground[0]==0x1234 && foreground[43*320]==0x1234 && foreground[44*320]!=0x1234);
    assert(draw(app.faceSceneCanvas)==updated);
    if(capture)ppm("foreground.ppm",foreground);
    f.event(SC_TIMER);
    assert(!f.drawer.currentMain() && draw(f.drawer.snapshot().faceSceneCanvas)==updated);
    sc_scene3d_mesh_ref stale{SC_SCENE3D_FOREGROUND,app.retainedMainToken,1};
    assert(f.call(SC_SCENE3D_MESH_COMMIT,stale)==SC_INVALID);
    sc_mini_app_view view{};assert(f.drawer.setMain(view));
    sc_scene3d_scope aScope{SC_SCENE3D_FOREGROUND,view.handle,0};
    assert(f.call(SC_SCENE3D_ROLE_OPEN,aScope)==SC_OK);
    assert(f.call(SC_SCENE3D_ROLE_CLOSE,aScope)==SC_OK);
    sc_scene3d_scope bScope{SC_SCENE3D_FOREGROUND,view.handle,0};
    assert(f.call(SC_SCENE3D_ROLE_OPEN,bScope)==SC_OK && aScope.token!=bScope.token);
    assert(f.call(SC_SCENE3D_ROLE_CLOSE,aScope)==SC_INVALID);
    assert(f.call(SC_SCENE3D_ROLE_CLOSE,bScope)==SC_OK);
    f.drawer.closeMain(view.handle);
    auto resumed=draw(f.drawer.snapshot().faceSceneCanvas);
    sc_scene3d_mesh_open pending{SC_SCENE3D_FACE,first.faceSceneToken,0,3,1};
    assert(f.call(SC_SCENE3D_MESH_OPEN,pending)==SC_OK);
    sc_scene3d_mesh_ref candidate{pending.role,pending.token,pending.revision};
    f.closing=true;
    assert(f.call(SC_SCENE3D_MESH_COMMIT,candidate)==SC_UNAVAILABLE);
    assert(f.call(SC_SCENE3D_MESH_CLOSE,candidate)==SC_OK);
    pending.revision=0;
    assert(f.call(SC_SCENE3D_MESH_OPEN,pending)==SC_UNAVAILABLE);
    assert(f.call(SC_SCENE3D_ROLE_OPEN,aScope)==SC_UNAVAILABLE);
    sc_scene3d_v2_frame frame{};
    assert(f.call(SC_MAIN_SCENE3D_V2,frame)==SC_UNAVAILABLE);
    f.event(SC_CLOSE);
    assert(!f.drawer.snapshot().faceSceneToken && !f.drawer.snapshot().faceSceneCanvas.visible() && f.drawer.snapshot().faceSceneRecovery);
    f.retained.close(f.drawer);f.mod.close();assert(f.frames==4);
    f.drawer.reset();
    assert(f.drawer.snapshot().faceSceneRecovery);
    f.drawer.finishFaceRecovery();
    assert(!f.drawer.snapshot().faceSceneRecovery && !f.drawer.snapshot().faceSceneToken);
    std::cout<<"slot "<<slot<<" ordinary package: 4 real frames, retained update, rejected invalid mesh, stale scope, face recovery\n";
    return {initial,updated,foreground,resumed};
}
void verifyBands(const Pixels& childImage) {
    Fixture f;
    sc_mini_app_view view{};
    assert(f.drawer.setMain(view));
    sc_scene3d_scope scope{SC_SCENE3D_FOREGROUND,view.handle,0};
    assert(f.call(SC_SCENE3D_ROLE_OPEN,scope)==SC_OK);
    sc_scene3d_mesh_open open{scope.role,scope.token,0,3,1};
    assert(f.call(SC_SCENE3D_MESH_OPEN,open)==SC_OK);
    // Independent oracle: bake the 90 degree parent rotation, child offset
    // and material tint into the mesh. Sample each time as a full viewport.
    struct Upload {
        sc_scene3d_mesh_write header;
        sc_scene3d_v2_vertex vertices[3];
        sc_scene3d_v2_triangle triangle;
    } upload{{{scope.role,scope.token,open.revision},0},
             {{1.25f,-1,0},{1.25f,1,0},{-.75f,0,0}}, {0,1,2,0x8000}};
    assert(f.call(SC_SCENE3D_MESH_WRITE,upload)==SC_OK);
    assert(f.call(SC_SCENE3D_MESH_COMMIT,upload.header.mesh)==SC_OK);
    sc_scene3d_pose pose{};
    pose.frame={upload.header.mesh,0x07e0,0,{0,0,6},{0,0,0},55};
    pose.ortho_half_height=1.25f;
    pose.ambient=0xffff;
    pose.node_count=pose.bands=1;
    auto& root=pose.nodes[0];
    root.triangle_count=1;
    root.w=1;
    root.tint=0xffff;
    auto render=[&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        assert(f.call(SC_MAIN_SCENE3D_POSE,pose)==SC_OK);
        return draw(f.drawer.snapshot().canvas);
    };
    const auto still=render();
    assert(still!=childImage);
    struct LayerTest {
        sc_scene3d_pose pose;
        sc_layer_command commands[2];
    } layer{pose,{{SC_LAYER_DISC,0x123456,{200,160,0,70,1}},{SC_LAYER_END}}};
    for(auto bad:{SC_LAYER_END,SC_LAYER_MASK_BEGIN,SC_LAYER_TILE,SC_LAYER_LENS}) {
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        layer.commands[1].kind=bad;
        assert(f.call(SC_MAIN_SCENE3D_COMPOSE,layer)==SC_LIMIT);
        assert(draw(f.drawer.snapshot().canvas)==still);
    }
    layer.commands[1]=layer.commands[0];
    std::this_thread::sleep_for(std::chrono::milliseconds(45));
    assert(f.call(SC_MAIN_SCENE3D_COMPOSE,layer)==SC_OK);
    auto composite=draw(f.drawer.snapshot().canvas);
    assert(composite!=still && std::equal(still.begin(),still.begin()+44*320,composite.begin()));
    pose.bands=4;
    assert(render()==still);
    pose.bands=1;
    for (int i=0;i<4;++i) {
        root.translation.x=-.2f*i;
        auto full=render();
        const int start=(44+49*i)*320;
        assert(std::equal(full.begin()+start,full.begin()+start+49*320,childImage.begin()+start));
    }
    root.translation.x=0;
    pose.ambient=0;
    pose.diffuse=0xffff;
    pose.light_direction={0,0,-1};
    auto front=render();
    pose.light_direction.z=1;
    auto back=render();
    assert(front!=back);
    pose.light_direction.z=0;
    assert(f.call(SC_MAIN_SCENE3D_POSE,pose)==SC_INVALID);
    assert(draw(f.drawer.snapshot().canvas)==back);
    assert(!scene3d::validPose(pose,1,128));
    pose.diffuse=0;
    pose.bands=4;
    root.triangle_count=33;
    assert(!scene3d::validPose(pose,33,128));
    root.triangle_count=32;
    assert(scene3d::validPose(pose,32,128));
    std::cout<<"Rigid pose, flat light, zero delay, four independent time samples and cost cap passed\n";
}
void children() {
    Fixture f;
    sc_mini_app_view view{};
    assert(f.drawer.setMain(view));
    sc_scene3d_scope role{SC_SCENE3D_FOREGROUND,view.handle,0};
    child::Module child;
    auto invoke = [&](uint32_t op, const Bytes& bytes = {}) {
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        child.beginParentEvent();
        return child.call(op,bytes.data(),bytes.size(),view.handle,Fixture::dispatch,&f,
                          &f.drawer,f.retained.foregroundToken(view.handle));
    };
    auto packet = [&](std::string name,uint32_t permission) {
        std::ifstream file(name,std::ios::binary);
        Bytes wasm{std::istreambuf_iterator<char>(file),{}};
        assert(!wasm.empty());
        sc_child_open header{view.handle,permission,{}};
        auto hash = child::sha256(wasm.data(),wasm.size());
        std::copy(hash.begin(),hash.end(),header.sha256);
        Bytes bytes(sizeof(header));
        std::memcpy(bytes.data(),&header,sizeof(header));
        bytes.insert(bytes.end(),wasm.begin(),wasm.end());
        return bytes;
    };
    auto good = packet("child0.wasm",SC_CHILD_RETAINED);
    assert(invoke(SC_CHILD_OPEN,good)==SC_INVALID);
    assert(f.call(SC_SCENE3D_ROLE_OPEN,role)==SC_OK);
    assert(invoke(SC_CHILD_OPEN,packet("child0.wasm",SC_CHILD_SCENE3D))==SC_INVALID);
    assert(invoke(SC_CHILD_OPEN,good)==SC_OK);
    child.reconcile(f.drawer.currentMain());
    assert(child.active());
    auto first = f.drawer.snapshot();
    auto original = draw(first.canvas);
    assert(original[0]==0x1234 && original[44*320]==0x001f && original[142*320+160]==0xf800);
    assert(invoke(SC_CHILD_FRAME)==SC_OK);
    assert(draw(f.drawer.snapshot().canvas)[44*320]==0x07e0 && draw(first.canvas)==original);
    first={};
    assert(f.call(SC_SCENE3D_ROLE_CLOSE,role)==SC_OK);
    role.token=0;
    assert(f.call(SC_SCENE3D_ROLE_OPEN,role)==SC_OK);
    assert(invoke(SC_CHILD_FRAME)==SC_INVALID && !child.active());
    assert(invoke(SC_CHILD_OPEN,packet("child11.wasm",SC_CHILD_RETAINED))==SC_OK);
    assert(invoke(SC_CHILD_FRAME)==SC_OK);
    verifyBands(draw(f.drawer.snapshot().canvas));
    assert(invoke(SC_CHILD_CLOSE)==SC_OK);
    for (int mode=1;mode<=17;++mode) {
        if (mode==11) continue;
        auto bad = packet("child"+std::to_string(mode)+".wasm",SC_CHILD_RETAINED);
        assert(invoke(SC_CHILD_OPEN,bad)==SC_OK);
        assert(invoke(SC_CHILD_FRAME)==SC_INVALID && !child.active());
        assert(draw(f.drawer.snapshot().canvas)==original && !f.drawer.snapshot().faceSceneToken);
    }
    assert(f.call(SC_SCENE3D_ROLE_CLOSE,role)==SC_OK);
    assert(invoke(SC_CHILD_OPEN,packet("mixed.wasm",SC_CHILD_CANVAS|SC_CHILD_SCENE3D))==SC_OK);
    assert(draw(f.drawer.snapshot().canvas)[142*320+160]==0x07e0);
    assert(invoke(SC_CHILD_FRAME)==SC_OK);
    assert(draw(f.drawer.snapshot().canvas)[142*320+160]==0xf800);
    assert(invoke(SC_CHILD_CLOSE)==SC_OK);
    std::cout<<"Foreground lease, 16 atomic refusals and V1 mixed child passed\n";
}
void retryInterruptedFrames(Fixture& f, avatar3d::Input input) {
    const auto token=f.drawer.snapshot().faceSceneToken;
    assert(token);
    targetDrawer=&f.drawer;
    for (auto action : {Interruption::hide, Interruption::roundTrip,
                        Interruption::slowBand, Interruption::slowLayer}) {
        input.scene=action==Interruption::slowBand ? ui::None : ui::Book;
        ++input.revision;
        input.now+=100;
        input.palette.secondary=0x001f;
        const auto before=f.frames;
        const auto old=draw(f.drawer.snapshot().faceSceneCanvas);
        f.drawer.publishFaceFrame(faceSnapshot(token,input,{}),f.drawer.snapshot().faceVisibilityEpoch);
        pending=action;
        f.lastPresent=SC_INVALID;
        f.event(SC_TIMER);
        assert(pending==Interruption::none && f.lastPresent==SC_BUSY && f.delay==40);
        assert(f.frames==before && draw(f.drawer.snapshot().faceSceneCanvas)==old);
        if(action==Interruption::hide) f.drawer.closeMain(interruptView.handle);
        if(action==Interruption::hide || action==Interruption::roundTrip) {
            f.event(SC_TIMER);
            assert(f.frames==before && f.delay==40);
        }
        // A fresh input must reach the screen through the original module and token.
        input.now+=100;
        input.palette.secondary=before%2 ? 0x07e0 : 0xf800;
        f.drawer.publishFaceFrame(faceSnapshot(token,input,{}),f.drawer.snapshot().faceVisibilityEpoch);
        f.event(SC_TIMER);
        auto resumed=f.drawer.snapshot();
        assert(resumed.faceSceneToken==token && f.frames==before+1 && f.lastPresent==SC_OK);
        auto pixels=draw(resumed.faceSceneCanvas);
        assert(pixels!=old && pixels.front()==input.palette.secondary);
    }
    targetDrawer=nullptr;
    std::cerr<<"Wasm survived hide, round-trip, mesh timeout and layer timeout on one lease\n";
}

void standardFace() {
    std::ifstream initial("face-initial.scmod",std::ios::binary);
    Bytes bundled{std::istreambuf_iterator<char>(initial),{}};
    std::ifstream file("face-slot.scmod",std::ios::binary);
    Bytes bytes{std::istreambuf_iterator<char>(file),{}};
    std::ofstream captures("faces.rgb565",std::ios::binary);
    std::ofstream samples("faces.csv");
    auto capture=[&](const avatar3d::Input& input,const Pixels& reference,const Pixels& actual,unsigned diff) {
        samples<<input.now<<","<<input.scene<<","<<input.reaction<<","<<input.effect<<","<<diff<<"\n";
        for(auto* p:{&reference,&actual})
            captures.write(reinterpret_cast<const char*>(p->data()),p->size()*sizeof(uint16_t));
        assert(captures && samples);
    };
    Fixture a,b;
    for (auto* f : {&a,&b}) {
        mod_loader::SlotReader slots[2]{};
        assert(bytes==bundled);
        slots[f==&b]={f==&b?&bytes:&bundled,bytes.size(),readSlot};
        assert(mod_loader::loadSlots(f->mod,Fixture::dispatch,f,nullptr,nullptr,slots,crc)==mod_loader::Installed::loaded);
        f->event(SC_CONTEXT_CREATED);
        sc_face_frame empty{};
        empty.token=f->drawer.snapshot().faceSceneToken;
        assert(f->call(SC_FACE_FRAME_READ,empty)==SC_BUSY);
        f->event(SC_TIMER);
        assert(!f->frames);
    }
    avatar3d::Renderer native;
    avatar3d::Input input{ui::None,1,0,Emotion::neutral,1,1,0,false,{},{}};
    unsigned differences=0;
    uint64_t gas=0;
    for (auto emotion : {Emotion::neutral,Emotion::happy}) {
        for (int i=-1; i<=12; ++i) {
            input.now+=50;
            input.emotion=emotion;
            input.left=i<0 ? 1.f : i/12.f;
            input.right=i<0 ? 1.f : 1-input.left;
            input.mouth=i<0 ? 0 : input.left;
            assert(native.prepare(input,{}));
            Pixels expected{};
            native.draw({expected.data(),320,240,320});
            for (auto* f : {&a,&b}) {
                auto token=f->drawer.snapshot().faceSceneToken;
                f->drawer.publishFaceFrame(faceSnapshot(token,input,{}),f->drawer.snapshot().faceVisibilityEpoch);
                auto previous=f->frames;
                f->event(SC_TIMER);
                assert(f->frames==previous+1);
                gas=std::max(gas,f->mod.consumedGas());
            }
            auto actual=draw(a.drawer.snapshot().faceSceneCanvas);
            assert(actual==draw(b.drawer.snapshot().faceSceneCanvas));
            unsigned diff=0;
            for (size_t j=0; j<expected.size(); ++j) diff+=expected[j]!=actual[j];
            if (diff) std::cerr<<"emotion "<<int(emotion)<<" step "<<i<<" mismatch "<<diff<<"\n";
            capture(input,expected,actual,diff);
            differences+=diff;
        }
    }
    input.emotion=Emotion::neutral;
    input.left=input.right=1;
    input.mouth=0;
    unsigned worst=0, unequal=0;
    auto sample=[&](avatar3d::Touch touch, bool exact) {
        input.now+=50;
        assert(native.prepare(input,touch));
        Pixels expected{};
        native.draw({expected.data(),320,240,320});
        for (auto* f : {&a,&b}) {
            auto token=f->drawer.snapshot().faceSceneToken;
            f->drawer.publishFaceFrame(faceSnapshot(token,input,touch),f->drawer.snapshot().faceVisibilityEpoch);
            unsigned previous=f->frames;
            f->event(SC_TIMER);
            assert(f->frames==previous+1);
            gas=std::max(gas,f->mod.consumedGas());
        }
        auto actual=draw(a.drawer.snapshot().faceSceneCanvas);
        assert(actual==draw(b.drawer.snapshot().faceSceneCanvas));
        unsigned diff=0;
        for (size_t j=0;j<expected.size();++j) diff+=actual[j]!=expected[j];
        capture(input,expected,actual,diff);
        worst=std::max(worst,diff);
        unequal+=diff!=0;
        if (diff) std::cerr<<"touch sample "<<input.now<<" mismatch "<<diff<<"\n";
        // Projected eye contours use fewer samples in Wasm. Keep a strict
        // whole-image budget even for rotation, with exact A/B equality.
        assert(diff<=(exact ? 0u : 24u));
        return actual;
    };
    const auto front=sample({},true);
    for (auto emotion : {Emotion::angry,Emotion::sad,Emotion::doubtful,Emotion::sleepy,
                         Emotion::hot,Emotion::cold}) {
        input.emotion=emotion;
        sample({},true);
    }
    input.emotion=Emotion::neutral;
    sample({1,140,120},true);
    const auto rotated=sample({1,204,160},false);
    assert(rotated!=front && sample({},false)==rotated);
    sample({2,110,120,190,120},false);
    const auto zoom=sample({2,70,120,230,120},false);
    assert(zoom!=rotated && sample({},false)==zoom);
    sample({1,140,120},false);
    sample({},false);
    sample({1,140,120},false);
    assert(sample({},true)==front);
    input.motion={{.6f,-1},{-.6f,1},4};
    input.palette={0x07e0,0x001f};
    input.speaking=true;
    input.mouth=.75f;
    const auto speaking=sample({},true);
    assert(speaking!=front);
    VisualTrack track{};
    track.animation.count=1;
    track.animation.plan.duration_ms=500;
    track.animation.keys[0].yaw=.3f;
    track.animation.keys[0].roll=.14f;
    track.animation.keys[0].scale=1.1f;
    track.animation.keys[0].x=12;
    assert(track.valid());
    input.visual=&track;
    input.clockMs=100;
    assert(sample({},false)!=speaking);
    input.clockMs=500;
    assert(sample({},true)==speaking);
    input.visual=nullptr;
    input.scene=ui::Frown;
    ++input.revision;
    sample({},true);
    input.now+=40;
    sample({},false);
    input.turn=true;
    input.now+=680;
    sample({},false);
    input.turn=false;
    input.scene=ui::None;
    ++input.revision;
    sample({},true);
    input.palette={0xffff,0};
    input.motion={};
    input.speaking=false;
    input.mouth=0;
    for(int g=0;g<=ui::Reset;++g) {
        std::cerr<<"scene "<<g<<"\n";
        input.scene=g;
        ++input.revision;
        sample({},false);
        input.now+=1170;
        sample({},false);
    }
    // Reset advances without new selections, including the wrap back to Frown.
    for(int i=1;i<=21;++i) {
        input.now+=2350;
        sample({},false);
    }
    input.scene=ui::Demo;
    ++input.revision;
    sample({},false);
    input.now+=5700;
    sample({},false);
    input.scene=ui::None;
    ++input.revision;
    input.tracked.left=expression::HandState{expression::HandShape::peace,{67,136},.4f};
    input.tracked.right=expression::HandState{expression::HandShape::fist,{284,108},-.2f};
    auto tracked=sample({},false);
    assert(tracked!=front);
    track.animation.hands_mask=3;
    for(int i=0;i<2;++i) {
        auto& h=track.animation.keys[0].hands[i];
        h.x=i?230:70;
        h.y=165;
        h.pitch=.23f;
        h.roll=.15f;
        h.curl[0]=.8f;
        h.curl[2]=.5f;
    }
    assert(track.valid());
    input.visual=&track;
    input.clockMs=100;
    assert(sample({},false)!=tracked);
    input.visual=nullptr;
    input.tracked={};
    for(auto g:{ui::Book,ui::DJ,ui::Mug,ui::Camera,ui::Mic}) {
        input.reaction=g;
        input.effect=ui::Sleep;
        input.effectStart=input.now;
        sample({},false);
        input.now+=580;
        input.effect=ui::Cry;
        sample({},false);
    }
    input.reaction=-1;
    input.effect=-1;
    input.scene=ui::Free;
    ++input.revision;
    sample({},false);
    input.now+=250; // Finish the smile transition before comparing the released hand.
    auto beforeDrag=sample({1,86,200},false);
    auto dragged=sample({1,128,156},false);
    assert(dragged!=beforeDrag && sample({},false)==dragged);
    input.scene=ui::DJ;
    ++input.revision;
    input.effect=ui::Angry;
    input.effectStart=input.now;
    sample({},false);
    input.now+=124;
    sample({},false);
    input.effect=-1;
    std::cerr<<"compared "<<a.frames<<" A/B pairs, native exact "<<a.frames-unequal<<", peak gas "<<a.peak<<"\n";
    std::cerr<<"touch, zoom, double tap, gaze, palette, speech and visual track worst diff "<<worst<<"\n";
    for (auto* f : {&a,&b}) {
        const auto beforePause=f->frames;
        auto prior=draw(f->drawer.snapshot().faceSceneCanvas);
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        f->drawer.publishFaceFrame(faceSnapshot(f->drawer.snapshot().faceSceneToken,input,{}),f->drawer.snapshot().faceVisibilityEpoch);
        assert(f->mod.event(SC_TIMER) && f->delay==1);
        assert(f->frames==beforePause && draw(f->drawer.snapshot().faceSceneCanvas)==prior);
        sc_mini_app_view view{};
        assert(f->drawer.setMain(view));
        f->event(SC_TIMER);
        f->drawer.closeMain(view.handle);
        f->event(SC_TIMER);
        assert(f->frames==beforePause);
        sc_face_frame paused{};
        paused.token=f->drawer.snapshot().faceSceneToken;
        assert(f->call(SC_FACE_FRAME_READ,paused)==SC_BUSY);
        auto token=f->drawer.snapshot().faceSceneToken;
        f->drawer.publishFaceFrame(faceSnapshot(token,input,{}),f->drawer.snapshot().faceVisibilityEpoch);
        f->event(SC_TIMER);
        assert(f->frames==beforePause+1);
        // An entire cover/uncover cycle fits between two guest callbacks.
        const auto epoch=f->drawer.snapshot().faceVisibilityEpoch;
        const auto delayed=faceSnapshot(token,input,{});
        assert(f->drawer.snapshot().hasFaceFrame());
        assert(f->mod.event(SC_TIMER) && f->delay==1);
        assert(f->drawer.setMain(view));
        f->drawer.closeMain(view.handle);
        f->drawer.publishFaceFrame(delayed,epoch);
        assert(f->drawer.readFaceFrame(paused)==SC_BUSY);
        const auto fresh=f->drawer.snapshot().faceVisibilityEpoch;
        assert(fresh!=epoch);
        f->drawer.publishFaceFrame(delayed,fresh);
        f->event(SC_TIMER);
        assert(f->frames==beforePause+1 && f->delay==40);
        f->event(SC_TIMER);
        assert(f->frames==beforePause+2);
        retryInterruptedFrames(*f,input);
        f->closing=true;
        f->event(SC_CLOSE);
        const auto recovery=f->drawer.snapshot();
        assert(!recovery.faceSceneToken && recovery.faceSceneRecovery && !recovery.hasFaceFrame());
        sc_face_frame stale{};
        stale.token=token;
        assert(f->drawer.readFaceFrame(stale)==SC_INVALID);
    }
    std::cerr<<"28 standard Wasm A/B frames, native mismatched pixels "<<differences<<" peak gas "<<std::max(gas,a.peak)<<"\n";
    assert(!differences);
}
int main(int argc,char**argv){
    standardFace();
    children();
    assert(argc==2);
    std::ifstream file(argv[1],std::ios::binary);Bytes archive{std::istreambuf_iterator<char>(file),{}};
    assert(!archive.empty());
    auto a=run(archive,0,true),b=run(archive,1,false);
    assert(a==b);
    archive.back()^=1;
    Fixture invalid;mod_loader::SlotReader slots[2]{{&archive,archive.size(),readSlot},{}};
    assert(mod_loader::loadSlots(invalid.mod,Fixture::dispatch,&invalid,nullptr,nullptr,slots,crc)==mod_loader::Installed::invalid);
    std::cout<<"A/B pixel-identical; corrupt normal package rejected; no native face fallback\n";
}