// Size-optimized clang emits guest-side aggregate copies that exceed the
// normal event budget in dense scenes. Keep the same public loader limits.
#if defined(__OPTIMIZE_SIZE__)
#error "Build with mod.py build --speed for the ordinary Wasm event budget"
#endif
#include "controls.hpp"
#include "layers.hpp"
#include <stackchan/mod.hpp>
#include <stackchan/scene3d_v2.hpp>

using namespace stackchan;
namespace {
RetainedScene face;
constexpr float unit = 1.f / 16.f;
using standard_face::clamp;
standard_face::Controls controls;
int nearest(float v) { return int(v < 0 ? v - .5f : v + .5f); }

struct Mesh {
    sc_scene3d_v2_vertex vertices[224];
    sc_scene3d_v2_triangle triangles[224];
    unsigned count, faces;
    uint16_t color;
    float scale;

    void point(float x, float y) {
        vertices[count++] = {(x - 160) * scale, (120 - y) * scale, 0};
    }
    void fan(unsigned first) {
        for (unsigned i = first + 2; i < count; ++i)
            triangles[faces++] = {uint16_t(first),uint16_t(i-1),uint16_t(i),color};
    }
    void eye(float x, float y, float open, float smile) {
        float lid = 12 - 2 * nearest(12 * clamp(open,0,1));
        if (smile) lid = (lid + 12) * (1-.4f*smile) - 12;
        const float bottom = clamp(12-10*smile,2,8);
        if (lid >= bottom) return;
        const auto first = count;
        const float top = clamp(lid,-8,8);
        // Circle half-widths at pixel centres, sqrt(8^2 - (i+.5)^2).
        // Only the moving lid needs a square root at run time.
        constexpr static float widths[]{7.98436f,7.85812f,7.59934f,7.19375f,
                                        6.61438f,5.80948f,4.66369f,2.78388f};
        float edge = __builtin_sqrtf(clamp(64-top*top,0,64));
        point(x+edge,y+top);
        for (int i=-8;i<bottom;++i)
            if (i+.5f>top && i+.5f<bottom) point(x+widths[i<0 ? -1-i : i],y+i+.5f);
        if (bottom<8) {
            float end=__builtin_sqrtf(64-bottom*bottom);
            point(x+end,y+bottom);
            point(x-end,y+bottom);
        } else point(x,y+8);
        for (int i=7;i>=-8;--i)
            if (i+.5f>top && i+.5f<bottom) point(x-widths[i<0 ? -1-i : i],y+i+.5f);
        if (edge) point(x-edge,y+top);
        fan(first);
    }
    void brow(float center, float y, float slope, int side, float r) {
        auto first = count;
        point(center-side*16,y-slope-r);
        point(center+side*16,y+slope-r);
        point(center+side*16,y+slope+r);
        point(center-side*16,y-slope+r);
        fan(first);
    }
    void build(const sc_face_motion_pose& p, const standard_face::Head& h) {
        count = faces = 0;
        color = p.primary;
        eye(90+nearest(2*clamp(p.left_x,-1,1)),93+nearest(2*clamp(p.left_y,-1,1)),h.left,h.smile);
        eye(230+nearest(2*clamp(p.right_x,-1,1)),96+nearest(2*clamp(p.right_y,-1,1)),h.right,h.smile);
        if (h.brow && h.strength>0) {
            const float slope = h.brow==3 ? 7 : h.brow==2 ? -8 : -3;
            const int offset = h.brow==1 ? 64 : 70;
            float shift=7*(1-h.strength);
            brow(160-offset,71-shift,slope,-1,2.5f*h.strength);
            brow(160+offset,74-shift,slope,1,2.5f*h.strength);
        }
        const float mouth = clamp(h.mouth,0,1);
        const float width = 90-40*mouth, height = 8+50*mouth;
        const int x = 115+nearest((90-width)/2), y = 119+nearest((58-height)/2);
        auto first = count;
        point(x,y);
        point(x+nearest(width),y);
        point(x+nearest(width),y+nearest(height));
        point(x,y+nearest(height));
        fan(first);
    }
} mesh;

// All stages use the same display sample. Only the final present publishes
// pixels. A hidden or replaced face invalidates the unfinished frame.
enum class Stage { Head, Props, Notes, Effects, Motion, Hands };
Stage stage;
acting::ui::GestureState state;
acting::hands::Motion motion;
namespace layer=acting::scene;
Status draw(const sc_face_frame& input) {
    using namespace acting::ui;
    static uint32_t revision;
    static int reaction;
    static bool initialized;
    if (!initialized || input.revision!=revision || input.reaction!=reaction) {
        if (input.revision!=revision) controls={};
        motion={};
        initialized=true;
        revision=input.revision;
        reaction=input.reaction;
        auto selected=reaction<0 ? input.scene : reaction;
        state.cycling=selected==Reset;
        state.gesture=state.cycling ? Frown : Gesture(selected);
        state.gestureStart=input.now_ms;
        state.wideFace=true;
        controls.select(state.gesture==Demo);
    }
    state.lastFrame=input.now_ms;
    state.advance(input.now_ms);
    auto elapsed=input.now_ms-state.gestureStart;
    bool grabbed=motion.handle(state,input.contacts,(input.x-40)*2,input.y*2);
    if(grabbed) controls.cancelTap();
    auto held=controls.update(input,state.gesture==Demo ? elapsed : input.now_ms,grabbed);
    if(input.turn) {
        float angle=(elapsed%3600)*.00174532925f;
        held.yaw=.43f*acting::sinf(angle);
        held.pitch=.25f*acting::sinf(2*angle);
    }
    const auto emotion=Emotion(input.pose.emotion);
    float awake=emotion==Emotion::sleepy ? .5f : 1.f;
    held.left=input.pose.left_open*awake;
    held.right=input.pose.right_open*awake;
    held.mouth=input.pose.mouth;
    held.smile=emotion==Emotion::happy;
    if(emotion==Emotion::angry || emotion==Emotion::sad || emotion==Emotion::doubtful) {
        held.brow=emotion==Emotion::angry ? 2 : emotion==Emotion::sad ? 3 : 1;
        held.strength=1;
    }
    if(reaction<0) state.applyExpression(held,elapsed);
    if(input.speaking || input.pose.mouth>0) held.mouth=input.pose.mouth;
    mesh.scale = unit * held.zoom * (input.animated ? input.visual.scale : 1.f);
    mesh.build(input.pose,held);
    auto candidate = face.begin(mesh.count,mesh.faces);
    if (candidate.isErr()) return Status::err(candidate.error());
    auto ref = candidate.value();
    const unsigned size = mesh.count*sizeof(mesh.vertices[0]);
    auto status = face.write(ref,0,mesh.vertices,size);
    if (status.isOk()) status = face.write(ref,size,mesh.triangles,mesh.faces*sizeof(mesh.triangles[0]));
    if (status.isOk()) status = face.commit(ref);
    if (status.isErr()) {
        face.discard(ref);
        return status;
    }
    auto& pose=acting::scene::frame.pose;
    pose.frame = {ref,input.pose.secondary,0,{0,0,685*unit},{0,0,0},25.057616f};
    pose.ambient = 0xffff;
    pose.node_count = 2;
    pose.bands = 1;
    auto& head = pose.nodes[0];
    standard_face::orient(head,held,input);
    head.translation = {held.x*unit,(held.y-input.pose.breath)*unit,held.z*unit};
    if (input.animated) {
        head.translation.x += input.visual.x*unit;
        head.translation.y += input.visual.y*unit;
        head.translation.z += input.visual.z*unit;
    }
    auto& plane = pose.nodes[1];
    plane.parent = 1;
    plane.w = 1;
    plane.tint = 0xffff;
    plane.triangle_count = mesh.faces;
    plane.translation.z = 145*unit;
    if(state.gesture==None && input.effect<0 && !input.hands_mask &&
       !input.hands[0].visible && !input.hands[1].visible) return face.presentPose(pose);
    layer::used=0;
    stage=Stage::Props;
    return Status::ok({});
}
Status props(const sc_face_frame& input) {
    using namespace acting::ui;
    layer::Point eyes[2]{};
    if(state.gesture==Cry || input.effect==Cry) {
        const auto& q=layer::frame.pose.nodes[0];
        for(int i=0;i<2;i++) {
            float x=(i?70:-70)*mesh.scale, y=(i?24:27)*mesh.scale,z=145*unit;
            float u=2*(q.y*z-q.z*y),v=2*(q.z*x-q.x*z),w=2*(q.x*y-q.y*x);
            float d=1080/(685*unit-(z+q.w*w+q.x*v-q.y*u+q.translation.z));
            eyes[i]={240+d*(x+q.w*u+q.y*w-q.z*v+q.translation.x),
                     240-d*(y+q.w*v+q.z*u-q.x*w+q.translation.y)};
        }
    }
    if(stage==Stage::Props) {
        layer::paint(eyes,state,input.pose.secondary);
        stage=layer::musical(state.gesture) ? Stage::Notes : Stage::Effects;
        if(stage==Stage::Effects && input.effect<0) stage=Stage::Motion;
        return Status::ok({});
    }
    if(input.effect>=0 && input.effect!=state.gesture) {
        GestureState fx{};
        fx.gesture=Gesture(input.effect);
        fx.lastFrame=input.now_ms;
        fx.gestureStart=input.effect_start_ms;
        fx.wideFace=true;
        layer::paint(eyes,fx,input.pose.secondary);
    }
    stage=Stage::Motion;
    return Status::ok({});
}
Status hands(const sc_face_frame& input) {
    for(int i=0;i<2;++i) {
        int side=i ? motion.front : 1-motion.front;
        auto h=motion.current[side];
        const auto& tracked=input.hands[side];
        if(tracked.visible && tracked.shape<5 && __builtin_isfinite(tracked.rotation)) {
            h={};
            h.visible=true;
            h.x=int((tracked.x-40)*2)-136;
            h.y=int(tracked.y*2)-136;
            h.roll=side ? -tracked.rotation : tracked.rotation;
            h.from=h.to=tracked.shape;
        }
        const float* curls=nullptr;
        if(input.hands_mask & (1u<<side)) {
            const auto& target=input.visual.hands[side];
            h={};
            h.visible=true;
            h.x=int(target.x*2)-216;
            h.y=int(target.y*2)-136;
            h.yaw=target.yaw;
            h.pitch=target.pitch;
            h.roll=side ? -target.roll : target.roll;
            curls=target.curl;
        }
        if(h.visible) acting::hands::draw(side,h,state,curls);
    }
    stage=Stage::Head;
    return layer::used ? face.compose(layer::frame,layer::used) : face.presentPose(layer::frame.pose);
}
Status start(StackchanContext& ctx) {
    auto caps = RetainedScene::capabilities(SC_SCENE3D_FACE);
    constexpr unsigned required=SC_SCENE3D_V2_RIGID|SC_SCENE3D_V2_LAYERS;
    if (caps.isErr() || (caps.value().features & required)!=required) return Status::err(SC_UNAVAILABLE);
    auto opened = RetainedScene::open(SC_SCENE3D_FACE);
    if (opened.isErr()) return Status::err(opened.error());
    face = opened.value();
    return ctx.lifecycle.schedule(40);
}
Status tick(StackchanContext& ctx) {
    static sc_face_frame input;
    static sc_face_frame current;
    auto status=face.readFaceFrame(stage==Stage::Head ? input : current);
    if(status.isOk() && stage!=Stage::Head &&
       (current.revision!=input.revision || current.reaction!=input.reaction ||
        current.effect!=input.effect || current.effect_start_ms!=input.effect_start_ms ||
        current.animated!=input.animated || current.now_ms-input.now_ms>120)) status=Status::err(SC_BUSY);
    if(status.isOk()) {
        switch(stage) {
        case Stage::Head: status=draw(input); break;
        case Stage::Notes:
            layer::notes(state);
            stage=input.effect<0 ? Stage::Motion : Stage::Effects;
            break;
        case Stage::Effects:
        case Stage::Props: status=props(input); break;
        case Stage::Motion: motion.update(state,input.now_ms); stage=Stage::Hands; break;
        case Stage::Hands: status=hands(input); break;
        }
    }
    if(status.isErr()) stage=Stage::Head;
    if(stage!=Stage::Head) return ctx.lifecycle.schedule(1);
    if (status.isErr() && status.error() != SC_BUSY) return status;
    return ctx.lifecycle.schedule(40);
}
Status stop(StackchanContext&) { return face.close(); }
constexpr Mod provider{.onContextCreated=start,.onClose=stop,.onTimer=tick};
}
STACKCHAN_MOD(provider)
