#pragma once
#include "child_sha256.hpp"
#include "scene3d_retained.hpp"
#include "stackchan/drawer_model.hpp"
#include "child_profile.hpp"
#include "stackchan/child_abi.h"
#include "stackchan/mod_abi.h"
#include "stackchan/scene3d_validation.hpp"
#include "stackchan/mod_loader.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <new>

namespace stackchan::child {
class Module {
    using Dispatch = mod_loader::Dispatch;
    using Clock = std::chrono::steady_clock;
    struct Frame {
        uint32_t session;
        sc_mini_canvas header;
        sc_mini_draw draws[SC_CHILD_MAX_DRAW];
    } frame_{};
    static_assert(sizeof(Frame)==sizeof(uint32_t)+sizeof(sc_mini_canvas)+SC_CHILD_MAX_DRAW*sizeof(sc_mini_draw));
    struct SceneFrame {
        uint32_t session;
        sc_scene3d header;
        sc_scene3d_triangle triangles[SC_CHILD_MAX_TRIANGLES];
    } scene_{};
    static_assert(sizeof(SceneFrame)==sizeof(uint32_t)+sizeof(sc_scene3d)+SC_CHILD_MAX_TRIANGLES*sizeof(sc_scene3d_triangle));
    uint32_t session_{}, frameSize_{}, operation_{}, permission_{};
    bool violated_{}, used_{};
    uint32_t lease_{}, calls_{};
    bool opened_{};
    scene3d::RetainedStore meshes_;
    sc_scene3d_pose pending_{};
    std::unique_ptr<uint8_t[]> bytes_;
    mod_loader::Module guest_;
    Clock::time_point next_{};
    static int32_t dispatch(void* context,uint32_t op,uint8_t* data,uint32_t size) {
        return static_cast<Module*>(context)->stage(op,data,size);
    }
    int32_t deny() { violated_=true; return SC_INVALID; }
    // Never forward guest operations to the parent's dispatcher. Only the final
    // validated frame crosses the boundary, after the event returns successfully.
    int32_t retained(uint32_t op,uint8_t* data,uint32_t size) {
        if (++calls_ > SC_CHILD_RETAINED_CALLS || !data) return deny();
        constexpr auto role = SC_SCENE3D_FOREGROUND;
        switch (op) {
        case SC_SCENE3D_CAPS: {
            sc_scene3d_caps caps{};
            if (size != sizeof(caps)) return deny();
            std::memcpy(&caps,data,size);
            if (caps.role != role) return deny();
            caps = scene3d::caps(role);
            caps.max_vertices = SC_CHILD_RETAINED_VERTICES;
            caps.max_triangles = SC_CHILD_RETAINED_TRIANGLES;
            caps.max_mesh_bytes = scene3d::meshBytes(caps.max_vertices,caps.max_triangles);
            std::memcpy(data,&caps,size);
            return SC_OK;
        }
        case SC_SCENE3D_MESH_OPEN: {
            sc_scene3d_mesh_open request{};
            if (opened_ || size != sizeof(request)) return deny();
            std::memcpy(&request,data,size);
            if (request.vertex_count > SC_CHILD_RETAINED_VERTICES ||
                request.triangle_count > SC_CHILD_RETAINED_TRIANGLES) return deny();
            opened_ = true;
            if (meshes_.open(request) != SC_OK) return deny();
            std::memcpy(data,&request,size);
            return SC_OK;
        }
        case SC_SCENE3D_MESH_WRITE: {
            sc_scene3d_mesh_write write{};
            if (size <= sizeof(write)) return deny();
            std::memcpy(&write,data,sizeof(write));
            return meshes_.write(write,data+sizeof(write),size-sizeof(write)) == SC_OK ? SC_OK : deny();
        }
        case SC_SCENE3D_MESH_COMMIT:
        case SC_SCENE3D_MESH_CLOSE: {
            sc_scene3d_mesh_ref ref{};
            if (size != sizeof(ref)) return deny();
            std::memcpy(&ref,data,size);
            auto result = op == SC_SCENE3D_MESH_COMMIT ? meshes_.commit(ref) : meshes_.close(ref);
            return result == SC_OK ? SC_OK : deny();
        }
        case SC_MAIN_SCENE3D_POSE:
        case SC_MAIN_SCENE3D_V2: {
            const bool posed = op == SC_MAIN_SCENE3D_POSE;
            if (size != (posed ? sizeof(pending_) : sizeof(pending_.frame))) return deny();
            std::memcpy(&pending_,data,size);
            const auto* mesh = meshes_.snapshot(pending_.frame.mesh);
            if (!mesh || !scene3d::validCamera(pending_.frame)) return deny();
            if (posed && !scene3d::validPose(pending_,mesh->triangleCount,SC_CHILD_RETAINED_TRIANGLES))
                return deny();
            operation_ = op;
            frameSize_ = size;
            return SC_OK;
        }
        default:
            return deny();
        }
    }
    int32_t stage(uint32_t op,uint8_t* data,uint32_t size) {
        if (frameSize_ || violated_) return deny();
        if (permission_ == SC_CHILD_RETAINED) return retained(op,data,size);
        if (op==SC_MAIN_SCENE3D) {
            if (!(permission_&SC_CHILD_SCENE3D) || size<sizeof(uint32_t)+sizeof(sc_scene3d) ||
                size>sizeof(scene_)) return deny();
            std::memcpy(&scene_,data,size);
            if (scene_.session!=1 || !scene3d::validate(data+sizeof(uint32_t),size-sizeof(uint32_t),
                                                       1,SC_CHILD_MAX_TRIANGLES)) return deny();
            operation_=op;
            frameSize_=size;
            return SC_OK;
        }
        if(op!=SC_MAIN_CANVAS || !(permission_&SC_CHILD_CANVAS) || size<sizeof(frame_.session)+sizeof(frame_.header) ||
           size>sizeof(frame_)) return deny();
        std::memcpy(&frame_,data,size);
        if(frame_.session!=1 || frame_.header.handle!=1 || frame_.header.reserved ||
           frame_.header.count>SC_CHILD_MAX_DRAW ||
           size!=sizeof(frame_.session)+sizeof(frame_.header)+frame_.header.count*sizeof(sc_mini_draw))return deny();
        unsigned area=0;
        for(unsigned i=0;i<frame_.header.count;++i){
            auto& cmd=frame_.draws[i];
            if(!cmd.width || !cmd.height || cmd.x<0 || cmd.y<0 ||
               unsigned(cmd.x)+cmd.width>320 || unsigned(cmd.y)+cmd.height>196)return deny();
            if(cmd.kind==SC_MINI_RECT) {if(cmd.sprite!=255)return deny();}
            else if(cmd.kind==SC_MINI_GLYPH) {
                if(cmd.sprite<32 || cmd.sprite>126 || (cmd.height!=14 && cmd.height!=28) || cmd.width!=cmd.height)return deny();
            } else return deny();
            area+=unsigned(cmd.width)*cmd.height;
            if(area>320*196*2)return deny();
        }
        operation_=op;
        frameSize_=size;
        return SC_OK;
    }
    void clear() {
        guest_.close();
        bytes_.reset();
        meshes_.clear();
        lease_ = 0;
        session_=frameSize_=operation_=permission_=0;
        violated_=false;
    }
    int32_t event(uint32_t event,Dispatch present,void* context,expression::DrawerModel* drawer) {
        calls_ = 0;
        opened_ = false;
        frameSize_=0;violated_=false;
        if(!guest_.event(event) || violated_ || !frameSize_) {clear();return SC_INVALID;}
        int32_t status;
        if (lease_) {
            const auto* mesh = meshes_.snapshot(pending_.frame.mesh);
            pending_.frame.mesh.token = lease_;
            auto* pose = operation_ == SC_MAIN_SCENE3D_POSE ? &pending_ : nullptr;
            status = drawer && mesh ? drawer->setRetainedScene(pending_.frame,*mesh,pose) : SC_INVALID;
        } else {
            uint8_t* data;
            if (operation_==SC_MAIN_SCENE3D) {
                scene_.session=session_;
                data=reinterpret_cast<uint8_t*>(&scene_);
            } else {
                frame_.session=session_;
                data=reinterpret_cast<uint8_t*>(&frame_);
            }
            status=present(context,operation_,data,frameSize_);
        }
        if(status!=SC_OK){if(status!=SC_BUSY || event==SC_LAUNCH)clear();return status;}
        return SC_OK;
    }
public:
    ~Module(){clear();}
    bool active() const {return session_!=0;}
    void reset(){clear();}
    void reconcileLease(uint32_t token) { if (lease_ && lease_ != token) clear(); }
    void reconcile(uint32_t current){if(session_ && session_!=current)clear();}
    // Parent cannot fit multiple child executions into one parent event.
    void beginParentEvent() {used_=false;}
    int32_t call(uint32_t op,const uint8_t* data,uint32_t size,uint32_t current,Dispatch present,void* context,
                 expression::DrawerModel* drawer=nullptr,uint32_t token=0) {
        reconcile(current);
        if(op==SC_CHILD_CLOSE){if(size)return SC_INVALID;clear();return SC_OK;}
        reconcileLease(token);
        if (lease_ && (!drawer || !drawer->ownsRetainedRole(SC_SCENE3D_FOREGROUND,lease_))) {
            clear();
            return SC_INVALID;
        }
        if(used_ || !current || !present)return SC_BUSY;
        const auto now=Clock::now();
        if(now<next_)return SC_BUSY;
        used_=true;next_=now+std::chrono::milliseconds(40);
        if(op==SC_CHILD_FRAME){
            if(size || !active())return SC_INVALID;
            return event(SC_TIMER,present,context,drawer);
        }
        if(op!=SC_CHILD_OPEN || active() || !data || size<=sizeof(sc_child_open) ||
           size>sizeof(sc_child_open)+SC_CHILD_MAX_BYTES)return SC_INVALID;
        sc_child_open head{};
        std::memcpy(&head,data,sizeof(head));
        constexpr uint32_t permissions=SC_CHILD_CANVAS|SC_CHILD_SCENE3D;
        if(head.session!=current || !head.permission)return SC_INVALID;
        if (head.permission == SC_CHILD_RETAINED) {
            if (!drawer || !token || !drawer->ownsRetainedRole(SC_SCENE3D_FOREGROUND,token)) return SC_INVALID;
        } else if (head.permission&~permissions) return SC_INVALID;
        const auto* source=data+sizeof(head);
        const auto n=size-sizeof(head);
        if(sha256(source,n)!=std::to_array(head.sha256) || !childProfile(source,n))return SC_INVALID;
        bytes_.reset(new(std::nothrow) uint8_t[n]);
        if(!bytes_)return SC_LIMIT;
        std::memcpy(bytes_.get(),source,n);
        if(!guest_.open(bytes_.get(),n,dispatch,this,{128*1024,8*1024,750000,SC_CHILD_MAX_BYTES})){clear();return SC_INVALID;}
        permission_=head.permission;
        session_=current;
        if (permission_ == SC_CHILD_RETAINED) {
            lease_ = token;
            meshes_.bind(SC_SCENE3D_FOREGROUND,1);
        }
        return event(SC_LAUNCH,present,context,drawer);
    }
};
}
