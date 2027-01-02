#pragma once
#include "scene3d_retained.hpp"
#include "stackchan/drawer_model.hpp"

namespace stackchan::scene3d {
// Called only from the owning InstalledMod event thread. No renderer callback
// is retained, and the GFX renderer receives no guest pointer or executable code.
class RetainedRuntime {
    struct Binding {sc_scene3d_scope scope{};RetainedStore store;uint32_t sampleEpoch{};bool awaitingSample{};};
    Binding foreground_,face_;
    Binding* binding(uint32_t role){return role==SC_SCENE3D_FOREGROUND?&foreground_:role==SC_SCENE3D_FACE?&face_:nullptr;}
    template<class T> static bool read(const uint8_t* data,uint32_t size,T& value) {
        if(!data || size!=sizeof(T))return false;
        std::memcpy(&value,data,sizeof(value));return true;
    }
    bool owns(expression::DrawerModel& drawer,Binding& b,uint32_t token) {
        return token && token==b.scope.token && drawer.ownsRetainedRole(b.scope.role,token);
    }
    static void clear(Binding& b){b.store.clear();b.scope={};b.sampleEpoch=0;b.awaitingSample=false;}
public:
    uint32_t foregroundToken(uint32_t session) const {
        return foreground_.scope.main_session == session ? foreground_.scope.token : 0;
    }
    void sync(expression::DrawerModel& drawer) {
        for(auto* b:{&foreground_,&face_})
            if(b->scope.token && !drawer.ownsRetainedRole(b->scope.role,b->scope.token))clear(*b);
    }
    void close(expression::DrawerModel& drawer) {
        for(auto* b:{&foreground_,&face_}){
            if(b->scope.token)drawer.closeRetainedRole(b->scope);
            clear(*b);
        }
    }
    int32_t call(expression::DrawerModel& drawer,uint32_t op,uint8_t* data,uint32_t size, bool closing) {
        if (closing && op != SC_SCENE3D_ROLE_CLOSE && op != SC_SCENE3D_MESH_CLOSE)
            return SC_UNAVAILABLE;
        sync(drawer);
        switch(op){
        case SC_FACE_FRAME_READ: {
            sc_face_frame input{};
            if (!read(data,size,input) || !owns(drawer,face_,input.token)) return SC_INVALID;
            // Keep the public packet unchanged. The first read after a hidden
            // interval cancels any staged work, even if a fresh sample exists.
            uint32_t epoch{};
            const auto status = drawer.readFaceFrame(input,&epoch);
            if (status==SC_BUSY) face_.awaitingSample=true;
            if (status==SC_OK) {
                const bool changed=face_.sampleEpoch && face_.sampleEpoch!=epoch;
                if (changed && !face_.awaitingSample) {
                    face_.awaitingSample=true;
                    return SC_BUSY;
                }
                face_.sampleEpoch=epoch;
                face_.awaitingSample=false;
            }
            if (status == SC_OK) std::memcpy(data,&input,sizeof(input));
            return status;
        }
        case SC_SCENE3D_CAPS:{
            sc_scene3d_caps cap{};
            if(!read(data,size,cap))return SC_INVALID;
            const auto rc=drawer.retainedCaps(cap);
            if(rc==SC_OK) {
                cap.features|=SC_SCENE3D_V2_LAYERS;
                std::memcpy(data,&cap,sizeof(cap));
            }
            return rc;
        }
        case SC_SCENE3D_ROLE_OPEN:{
            sc_scene3d_scope scope{};
            if(!read(data,size,scope))return SC_INVALID;
            auto* b=binding(scope.role);
            if(!b)return SC_INVALID;
            if(b->scope.token)return SC_BUSY;
            const auto rc=drawer.openRetainedRole(scope);
            if(rc!=SC_OK)return rc;
            if(!b->store.bind(scope.role,scope.token))return SC_INVALID;
            b->scope=scope;std::memcpy(data,&scope,sizeof(scope));return SC_OK;
        }
        case SC_SCENE3D_ROLE_CLOSE:{
            sc_scene3d_scope scope{};
            if(!read(data,size,scope))return SC_INVALID;
            auto* b=binding(scope.role);
            if(!b || !owns(drawer,*b,scope.token) || b->scope.main_session!=scope.main_session)return SC_INVALID;
            const auto rc=drawer.closeRetainedRole(scope);
            if(rc==SC_OK)clear(*b);
            return rc;
        }
        case SC_SCENE3D_MESH_OPEN:{
            sc_scene3d_mesh_open open{};
            if(!read(data,size,open))return SC_INVALID;
            auto* b=binding(open.role);
            if(!b || !owns(drawer,*b,open.token))return SC_INVALID;
            const auto rc=b->store.open(open);
            if(rc==SC_OK)std::memcpy(data,&open,sizeof(open));
            return rc;
        }
        case SC_SCENE3D_MESH_WRITE:{
            sc_scene3d_mesh_write write{};
            if(!data || size<=sizeof(write))return SC_INVALID;
            std::memcpy(&write,data,sizeof(write));
            auto* b=binding(write.mesh.role);
            if(!b || !owns(drawer,*b,write.mesh.token))return SC_INVALID;
            return b->store.write(write,data+sizeof(write),size-sizeof(write));
        }
        case SC_SCENE3D_MESH_COMMIT:
        case SC_SCENE3D_MESH_CLOSE:{
            sc_scene3d_mesh_ref mesh{};
            if(!read(data,size,mesh))return SC_INVALID;
            auto* b=binding(mesh.role);
            if(!b || !owns(drawer,*b,mesh.token))return SC_INVALID;
            return op==SC_SCENE3D_MESH_COMMIT?b->store.commit(mesh):b->store.close(mesh);
        }
        case SC_MAIN_SCENE3D_COMPOSE:
        case SC_MAIN_SCENE3D_POSE: {
            sc_scene3d_pose pose{};
            if (!data || size<sizeof(pose) || size>sizeof(sc_scene3d_composition)) return SC_INVALID;
            const unsigned extra=size-sizeof(pose);
            if ((extra!=0)!=(op==SC_MAIN_SCENE3D_COMPOSE) || extra%sizeof(sc_layer_command)) return SC_INVALID;
            std::memcpy(&pose,data,sizeof(pose));
            const auto& ref = pose.frame.mesh;
            auto* b = binding(ref.role);
            if (!b || !owns(drawer,*b,ref.token)) return SC_INVALID;
            if(b->awaitingSample) return SC_BUSY;
            const auto* mesh = b->store.snapshot(ref);
            return mesh ? drawer.setRetainedScene(pose.frame,*mesh,&pose,data+sizeof(pose),extra/sizeof(sc_layer_command),b->sampleEpoch) : SC_INVALID;
        }
        case SC_MAIN_SCENE3D_V2:{
            sc_scene3d_v2_frame frame{};
            if(!read(data,size,frame))return SC_INVALID;
            auto* b=binding(frame.mesh.role);
            if(!b || !owns(drawer,*b,frame.mesh.token))return SC_INVALID;
            if(b->awaitingSample) return SC_BUSY;
            const auto* mesh=b->store.snapshot(frame.mesh);
            return mesh?drawer.setRetainedScene(frame,*mesh,nullptr,nullptr,0,b->sampleEpoch):SC_INVALID;
        }
        default:return SC_UNAVAILABLE;
        }
    }
};
}