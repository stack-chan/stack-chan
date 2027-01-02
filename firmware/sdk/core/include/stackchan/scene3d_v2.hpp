#pragma once
#include "mod.hpp"
#include "main_screen.hpp"
#include "stackchan/face_frame_abi.h"
#include "stackchan/scene3d_v2_abi.h"

namespace stackchan {
struct RetainedScene {
    uint32_t role{},token{},mainSession{};
    static Result<sc_scene3d_caps> capabilities(uint32_t role) {
        sc_scene3d_caps caps{};caps.role=role;
        auto status=detail::call(SC_SCENE3D_CAPS,&caps,sizeof(caps));
        return status.isErr()?Result<sc_scene3d_caps>::err(status.error()):Result<sc_scene3d_caps>::ok(caps);
    }
    static Result<RetainedScene> open(uint32_t role,MainScreenHandle screen={}) {
        sc_scene3d_scope scope{role,screen.session,0};
        auto status=detail::call(SC_SCENE3D_ROLE_OPEN,&scope,sizeof(scope));
        return status.isErr()?Result<RetainedScene>::err(status.error()):Result<RetainedScene>::ok({role,scope.token,screen.session});
    }
    Status close()const {return detail::write(SC_SCENE3D_ROLE_CLOSE,sc_scene3d_scope{role,mainSession,token});}
    Result<sc_scene3d_mesh_ref> begin(uint32_t vertices,uint32_t triangles)const {
        sc_scene3d_mesh_open m{role,token,0,vertices,triangles};
        auto status=detail::call(SC_SCENE3D_MESH_OPEN,&m,sizeof(m));
        return status.isErr()?Result<sc_scene3d_mesh_ref>::err(status.error()):Result<sc_scene3d_mesh_ref>::ok({role,token,m.revision});
    }
    Status write(sc_scene3d_mesh_ref mesh,uint32_t offset,const void* bytes,uint32_t size)const {
        if(mesh.role!=role || mesh.token!=token || !bytes || !size || size>SC_SCENE3D_V2_MAX_CHUNK)
            return Status::err(SC_INVALID);
        struct Packet {sc_scene3d_mesh_write header;uint8_t payload[SC_SCENE3D_V2_MAX_CHUNK];} packet;
        packet.header={mesh,offset};detail::copy(packet.payload,bytes,size);
        return detail::call(SC_SCENE3D_MESH_WRITE,&packet,sizeof(packet.header)+size);
    }
    Status commit(sc_scene3d_mesh_ref mesh)const {
        if(mesh.role!=role || mesh.token!=token)return Status::err(SC_INVALID);
        return detail::write(SC_SCENE3D_MESH_COMMIT,mesh);
    }
    Status discard(sc_scene3d_mesh_ref mesh)const {
        if(mesh.role!=role || mesh.token!=token)return Status::err(SC_INVALID);
        return detail::write(SC_SCENE3D_MESH_CLOSE,mesh);
    }
    Status readFaceFrame(sc_face_frame& input) const {
        if (role != SC_SCENE3D_FACE) return Status::err(SC_INVALID);
        input.token = token;
        return detail::call(SC_FACE_FRAME_READ,&input,sizeof(input));
    }
    Status compose(sc_scene3d_composition& packet, unsigned count) const {
        auto& ref=packet.pose.frame.mesh;
        if (!count || count>SC_LAYER_MAX || ref.role!=role || ref.token!=token) return Status::err(SC_INVALID);
        return detail::call(SC_MAIN_SCENE3D_COMPOSE,&packet,
                            sizeof(packet.pose)+count*sizeof(sc_layer_command));
    }
    Status presentPose(const sc_scene3d_pose& pose) const {
        if (pose.frame.mesh.role != role || pose.frame.mesh.token != token) return Status::err(SC_INVALID);
        sc_scene3d_pose packet;
        detail::copy(&packet,&pose,sizeof(packet));
        return detail::call(SC_MAIN_SCENE3D_POSE,&packet,sizeof(packet));
    }
    Status present(sc_scene3d_v2_frame frame)const {
        if(frame.mesh.role!=role || frame.mesh.token!=token)return Status::err(SC_INVALID);
        return detail::write(SC_MAIN_SCENE3D_V2,frame);
    }
};
}