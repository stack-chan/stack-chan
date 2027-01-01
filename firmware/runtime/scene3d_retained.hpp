#pragma once
#include "stackchan/mod_abi.h"
#include "stackchan/scene3d_v2_abi.h"
#include <cstddef>
#include <cstring>
#include <memory>
#include <limits>
#include <new>

namespace stackchan::scene3d {
static_assert(sizeof(sc_scene3d_v2_vertex)==12 && sizeof(sc_scene3d_v2_triangle)==8);
static_assert(sizeof(sc_scene3d_v2_frame)==44 && sizeof(sc_scene3d_mesh_write)==16);

constexpr uint32_t meshBytes(uint32_t vertices,uint32_t triangles) {
    return vertices*sizeof(sc_scene3d_v2_vertex)+triangles*sizeof(sc_scene3d_v2_triangle);
}
constexpr uint32_t maxMeshBytes=meshBytes(SC_SCENE3D_V2_MAX_VERTICES,SC_SCENE3D_V2_MAX_TRIANGLES);
constexpr bool role(uint32_t value){return value==SC_SCENE3D_FOREGROUND || value==SC_SCENE3D_FACE;}
inline sc_scene3d_caps caps(uint32_t value) {
    return {value,1,SC_SCENE3D_V2_INDEXED|SC_SCENE3D_V2_DYNAMIC|SC_SCENE3D_V2_RIGID,320,
            value==SC_SCENE3D_FACE?240u:196u,SC_SCENE3D_V2_MAX_VERTICES,
            SC_SCENE3D_V2_MAX_TRIANGLES,maxMeshBytes,SC_SCENE3D_V2_MAX_CHUNK};
}
inline bool validVertex(const sc_scene3d_v2_vertex& v) {
    return v.x>=-64 && v.x<=64 && v.y>=-64 && v.y<=64 && v.z>=-64 && v.z<=64;
}
inline bool validCamera(const sc_scene3d_v2_frame& f) {
    const float x=f.eye.x-f.target.x,z=f.eye.z-f.target.z;
    return !f.reserved && validVertex(f.eye) && validVertex(f.target) &&
        f.fov_degrees>=25 && f.fov_degrees<=100 && x*x+z*z>=.01f;
}
static_assert(sizeof(sc_scene3d_node)==48 && sizeof(sc_scene3d_pose)==456);
inline bool validPose(const sc_scene3d_pose& pose, uint32_t triangles, uint32_t budget) {
    if (!validCamera(pose.frame) || pose.reserved || !pose.node_count ||
        pose.node_count > SC_SCENE3D_V2_MAX_NODES || !pose.bands ||
        pose.bands > SC_SCENE3D_V2_MAX_BANDS || pose.delay_ms > SC_SCENE3D_V2_MAX_DELAY_MS ||
        (pose.bands == 1 && pose.delay_ms) || triangles > budget / pose.bands) return false;
    const auto height = pose.ortho_half_height;
    if (height != 0 && !(height >= .25f && height <= 64)) return false;
    const auto d = pose.light_direction;
    if (!validVertex(d) || (pose.diffuse && d.x*d.x+d.y*d.y+d.z*d.z < .01f)) return false;
    uint32_t total = 0;
    for (unsigned i=0; i<pose.node_count; ++i) {
        const auto& node = pose.nodes[i];
        const float norm = node.x*node.x + node.y*node.y + node.z*node.z + node.w*node.w;
        if (node.parent > i || node.reserved || !(norm >= .999f && norm <= 1.001f) ||
            !validVertex(node.translation) || !validVertex(node.velocity)) return false;
        total += node.triangle_count;
    }
    return total == triangles;
}
struct RetainedMesh {
    uint32_t revision{},vertexCount{},triangleCount{},size{};
    std::unique_ptr<uint8_t[]> bytes;
    sc_scene3d_v2_vertex vertex(uint32_t i)const {
        sc_scene3d_v2_vertex v{};std::memcpy(&v,bytes.get()+i*sizeof(v),sizeof(v));return v;
    }
    sc_scene3d_v2_triangle triangle(uint32_t i)const {
        sc_scene3d_v2_triangle t{};std::memcpy(&t,bytes.get()+vertexCount*sizeof(sc_scene3d_v2_vertex)+i*sizeof(t),sizeof(t));return t;
    }
    bool valid()const {
        for(uint32_t i=0;i<vertexCount;++i) if(!validVertex(vertex(i)))return false;
        for(uint32_t i=0;i<triangleCount;++i){
            auto t=triangle(i);
            if(t.a>=vertexCount || t.b>=vertexCount || t.c>=vertexCount)return false;
        }
        return true;
    }
};

// One published mesh plus one staging mesh per role. The caller serializes access.
// Render borrows the immutable committed mesh only for the synchronous call.
class RetainedStore {
    uint32_t token_{},role_{},serial_{},written_{};
    std::unique_ptr<RetainedMesh> staging_;
    std::unique_ptr<RetainedMesh> active_;
    bool owner(const sc_scene3d_mesh_ref& ref)const {
        return token_ && ref.token==token_ && ref.role==role_ && ref.revision;
    }
public:
    bool bind(uint32_t value,uint32_t token) {
        if(!role(value) || !token)return false;
        if(role_==value && token_==token)return true;
        clear();role_=value;token_=token;return true;
    }
    void clear(){staging_.reset();active_.reset();written_=token_=role_=0;}
    int32_t open(sc_scene3d_mesh_open& m) {
        if(!token_ || m.role!=role_ || m.token!=token_ || m.revision ||
           !m.vertex_count || m.vertex_count>SC_SCENE3D_V2_MAX_VERTICES ||
           !m.triangle_count || m.triangle_count>SC_SCENE3D_V2_MAX_TRIANGLES)return SC_INVALID;
        if(staging_)return SC_BUSY;
        auto next=std::unique_ptr<RetainedMesh>(new(std::nothrow) RetainedMesh);
        if(!next)return SC_LIMIT;
        next->vertexCount=m.vertex_count;next->triangleCount=m.triangle_count;
        next->size=meshBytes(m.vertex_count,m.triangle_count);
        next->bytes.reset(new(std::nothrow) uint8_t[next->size]);
        if(!next->bytes)return SC_LIMIT;
        if(serial_==std::numeric_limits<uint32_t>::max())return SC_LIMIT;
        ++serial_;
        m.revision=next->revision=serial_;written_=0;staging_=std::move(next);
        return SC_OK;
    }
    int32_t write(const sc_scene3d_mesh_write& h,const uint8_t* data,size_t size) {
        if(!owner(h.mesh) || !staging_ || staging_->revision!=h.mesh.revision ||
           !data || !size || size>SC_SCENE3D_V2_MAX_CHUNK || h.offset!=written_ ||
           size>staging_->size-written_)return SC_INVALID;
        std::memcpy(staging_->bytes.get()+written_,data,size);written_+=size;return SC_OK;
    }
    int32_t commit(const sc_scene3d_mesh_ref& h) {
        if(!owner(h) || !staging_ || staging_->revision!=h.revision || written_!=staging_->size)return SC_INVALID;
        if(!staging_->valid()){staging_.reset();written_=0;return SC_INVALID;}
        active_=std::move(staging_);written_=0;return SC_OK;
    }
    int32_t close(const sc_scene3d_mesh_ref& h) {
        if(!owner(h))return SC_INVALID;
        if(staging_ && staging_->revision==h.revision){staging_.reset();written_=0;return SC_OK;}
        if(active_ && active_->revision==h.revision){active_.reset();return SC_OK;}
        return SC_INVALID;
    }
    const RetainedMesh* snapshot(const sc_scene3d_mesh_ref& h)const {
        return owner(h) && active_ && active_->revision==h.revision?active_.get():nullptr;
    }
};
}