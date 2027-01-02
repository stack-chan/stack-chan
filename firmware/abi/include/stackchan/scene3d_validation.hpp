#pragma once
#include "mod_abi.h"
#include <cstddef>
#include <cstring>

namespace stackchan::scene3d {
static_assert(sizeof(sc_scene3d)==36 && sizeof(sc_scene3d_triangle)==40);
inline bool coordinate(float value) { return value >= -64.f && value <= 64.f; }
inline bool point(sc_point p) { return coordinate(p.x) && coordinate(p.y) && coordinate(p.z); }
inline bool camera(const sc_scene3d& h) {
    if (!point(h.eye) || !point(h.target) || !(h.fov_degrees >= 25 && h.fov_degrees <= 100)) return false;
    const float x=h.eye.x-h.target.x, z=h.eye.z-h.target.z;
    return x*x+z*z >= .01f; // The fixed world-up axis cannot be parallel to the view direction.
}
inline bool validate(const void* data,size_t size,uint16_t handle,unsigned limit=SC_SCENE3D_MAX_TRIANGLES) {
    sc_scene3d h{};
    if (!data || size<sizeof(h)) return false;
    std::memcpy(&h,data,sizeof(h));
    if (!handle || h.handle!=handle || h.reserved || h.count>limit || !camera(h) ||
        size!=sizeof(h)+size_t(h.count)*sizeof(sc_scene3d_triangle)) return false;
    const auto* bytes=static_cast<const unsigned char*>(data)+sizeof(h);
    for (unsigned i=0;i<h.count;++i) {
        sc_scene3d_triangle t{};
        std::memcpy(&t,bytes+i*sizeof(t),sizeof(t));
        if (t.reserved || !point(t.a) || !point(t.b) || !point(t.c)) return false;
    }
    return true;
}
}
