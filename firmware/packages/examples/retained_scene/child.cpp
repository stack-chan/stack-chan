#include <stackchan/child.hpp>
using namespace stackchan;

static sc_scene3d_mesh_ref mesh;
static struct {
    sc_scene3d_v2_vertex vertices[3];
    sc_scene3d_v2_triangle triangle;
} shape{{{-1,-1,0},{1,-1,0},{0,1,0}},{0,1,2,0xf800}};

extern "C" int32_t stackchan_abi_version() { return 1; }
extern "C" int32_t stackchan_event(uint32_t event) {
    auto scene = childForeground();
    if (event == SC_LAUNCH) {
        auto caps = scene.capabilities(scene.role);
        if (caps.isErr() || caps.value().height != 196 || caps.value().max_mesh_bytes != 4096)
            return SC_INVALID;
        auto opened = scene.begin(3,1);
        if (opened.isErr()) return SC_INVALID;
        mesh = opened.value();
        if (scene.write(mesh,0,&shape,sizeof(shape)).isErr() || scene.commit(mesh).isErr())
            return SC_INVALID;
    }
    if (event == SC_TIMER) {
#if TEST_MODE == 1
        RetainedScene::open(SC_SCENE3D_FACE);
#elif TEST_MODE == 2
        scene.begin(257,1);
#elif TEST_MODE == 3
        ChildCanvas{}.frame();
#elif TEST_MODE == 4
        RetainedScene::open(SC_SCENE3D_FOREGROUND, MainScreenHandle{1});
#elif TEST_MODE == 5
        scene.capabilities(SC_SCENE3D_FACE);
#elif TEST_MODE == 9
        detail::call(SC_HTTP_OPEN);
#elif TEST_MODE == 10
        for (int i=0;i<12;++i) scene.capabilities(scene.role);
#elif TEST_MODE == 17
        detail::call(SC_MAIN_SCENE3D_COMPOSE);
#elif TEST_MODE == 16
        sc_face_frame input{};
        input.token=1;
        detail::call(SC_FACE_FRAME_READ,&input,sizeof(input));
#elif TEST_MODE == 6
        mesh.token++;
#endif
    }
    sc_scene3d_v2_frame frame{mesh,uint16_t(event == SC_TIMER ? 0x07e0 : 0x001f),0,{0,0,6},{0,0,0},55};
#if TEST_MODE >= 11
    if (event == SC_TIMER) {
        sc_scene3d_pose pose{};
        pose.frame = frame;
        pose.ortho_half_height = 1.25f;
        pose.ambient = 0xffff;
        pose.node_count = 2;
        pose.bands = 4;
        pose.delay_ms = 300;
        auto& root = pose.nodes[0];
        root.z = root.w = .70710678f;
        root.velocity.x = 2;
        auto& tip = pose.nodes[1];
        tip.parent = 1;
        tip.triangle_count = 1;
        tip.translation.y = -.25f;
        tip.w = 1;
        tip.tint = 0x87ff;
#if TEST_MODE == 12
        tip.parent = 2;
#elif TEST_MODE == 13
        root.w = 0;
#elif TEST_MODE == 14
        pose.delay_ms = 351;
#elif TEST_MODE == 15
        pose.node_count = 9;
#endif
        return scene.presentPose(pose).error();
    }
#endif
    auto result = scene.present(frame);
#if TEST_MODE == 7
    if (event == SC_TIMER) __builtin_trap();
#elif TEST_MODE == 8
    if (event == SC_TIMER) scene.present(frame);
#endif
    return result.error();
}
