#pragma once
#include "stackchan/expression.hpp"
#include <cstddef>

namespace stackchan::scene3d { struct RetainedMesh; }
struct sc_scene3d_v2_frame;
struct sc_scene3d_pose;
namespace stackchan::expression {

class MiniCanvas {
    struct Storage;
    Storage *storage_ = nullptr;
    unsigned frame_ = 3;
    struct SceneStorage;
    SceneStorage* sceneStorage_ = nullptr;
    unsigned sceneFrame_ = 3;
    void releaseScene();
    int32_t presentScene(const void* data);
    int32_t presentRetained(const sc_scene3d_v2_frame&,const scene3d::RetainedMesh&,int viewportTop,const sc_scene3d_pose* = nullptr, const uint8_t* = nullptr, unsigned = 0);
    void drawScene(Surface surface) const;
    bool reserveStorage();
    void release();
    friend class DrawerModel;
    bool uploadSprite(const void *data, size_t size, uint16_t handle);
    bool present(const void *data, size_t size, uint16_t handle);
public:
    MiniCanvas() = default;
    MiniCanvas(const MiniCanvas &other);
    MiniCanvas &operator=(MiniCanvas other);
    ~MiniCanvas();
    bool visible() const { return frame_ < 3 || sceneFrame_ < 3; }
    void draw(Surface surface) const;
};

}
