#include "controls.hpp"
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
    void eye(float x, float y, float open, bool smile) {
        float lid = 12 - 2 * nearest(12 * clamp(open,0,1));
        if (smile) lid = (lid + 12) * .6f - 12;
        const float bottom = smile ? 2 : 8;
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
            if (i+.5f>top) point(x+widths[i<0 ? -1-i : i],y+i+.5f);
        if (smile) {
            point(x+7.745967f,y+2);
            point(x-7.745967f,y+2);
        } else point(x,y+8);
        for (int i=int(bottom)-1;i>=-8;--i)
            if (i+.5f>top) point(x-widths[i<0 ? -1-i : i],y+i+.5f);
        if (edge) point(x-edge,y+top);
        fan(first);
    }
    void brow(float center, float y, float slope, int side) {
        auto first = count;
        point(center-side*16,y-slope-2.5f);
        point(center+side*16,y+slope-2.5f);
        point(center+side*16,y+slope+2.5f);
        point(center-side*16,y-slope+2.5f);
        fan(first);
    }
    void build(const sc_face_motion_pose& p) {
        count = faces = 0;
        color = p.primary;
        const auto emotion = Emotion(p.emotion);
        const bool happy = emotion == Emotion::happy;
        const float awake = emotion == Emotion::sleepy ? .5f : 1.f;
        eye(90+nearest(2*clamp(p.left_x,-1,1)),93+nearest(2*clamp(p.left_y,-1,1)),awake*p.left_open,happy);
        eye(230+nearest(2*clamp(p.right_x,-1,1)),96+nearest(2*clamp(p.right_y,-1,1)),awake*p.right_open,happy);
        if (emotion==Emotion::angry || emotion==Emotion::sad || emotion==Emotion::doubtful) {
            const float slope = emotion==Emotion::sad ? 7 : emotion==Emotion::angry ? -8 : -3;
            const int offset = emotion==Emotion::doubtful ? 64 : 70;
            brow(160-offset,71,slope,-1);
            brow(160+offset,74,slope,1);
        }
        const float mouth = clamp(p.mouth,0,1);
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

Status draw(const sc_face_frame& input) {
    const auto held = controls.update(input);
    mesh.scale = unit * held.zoom * (input.animated ? input.visual.scale : 1.f);
    mesh.build(input.pose);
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
    static sc_scene3d_pose pose{};
    pose.frame = {ref,input.pose.secondary,0,{0,0,685*unit},{0,0,0},25.057616f};
    pose.ambient = 0xffff;
    pose.node_count = 2;
    pose.bands = 1;
    auto& head = pose.nodes[0];
    standard_face::orient(head,held,input);
    head.translation = {0,-input.pose.breath*unit,0};
    if (input.animated) {
        head.translation.x = input.visual.x*unit;
        head.translation.y += input.visual.y*unit;
        head.translation.z = input.visual.z*unit;
    }
    auto& plane = pose.nodes[1];
    plane.parent = 1;
    plane.w = 1;
    plane.tint = 0xffff;
    plane.triangle_count = mesh.faces;
    plane.translation.z = 145*unit;
    return face.presentPose(pose);
}
Status start(StackchanContext& ctx) {
    auto caps = RetainedScene::capabilities(SC_SCENE3D_FACE);
    if (caps.isErr() || !(caps.value().features & SC_SCENE3D_V2_RIGID)) return Status::err(SC_UNAVAILABLE);
    auto opened = RetainedScene::open(SC_SCENE3D_FACE);
    if (opened.isErr()) return Status::err(opened.error());
    face = opened.value();
    return ctx.lifecycle.schedule(40);
}
Status tick(StackchanContext& ctx) {
    static sc_face_frame input;
    auto status = face.readFaceFrame(input);
    if (status.isOk()) status = draw(input);
    if (status.isErr() && status.error() != SC_BUSY) return status;
    return ctx.lifecycle.schedule(40);
}
Status stop(StackchanContext&) { return face.close(); }
constexpr Mod provider{.onContextCreated=start,.onClose=stop,.onTimer=tick};
}
STACKCHAN_MOD(provider)
