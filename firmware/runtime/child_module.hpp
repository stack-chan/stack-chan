#pragma once
#include "child_sha256.hpp"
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
    std::unique_ptr<uint8_t[]> bytes_;
    mod_loader::Module guest_;
    Clock::time_point next_{};
    static int32_t dispatch(void* context,uint32_t op,uint8_t* data,uint32_t size) {
        return static_cast<Module*>(context)->stage(op,data,size);
    }
    int32_t deny() { violated_=true; return SC_INVALID; }
    int32_t stage(uint32_t op,const uint8_t* data,uint32_t size) {
        if (frameSize_) return deny();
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
        session_=frameSize_=operation_=permission_=0;
        violated_=false;
    }
    int32_t event(uint32_t event,Dispatch present,void* context) {
        frameSize_=0;violated_=false;
        if(!guest_.event(event) || violated_ || !frameSize_) {clear();return SC_INVALID;}
        uint8_t* data;
        if (operation_==SC_MAIN_SCENE3D) {
            scene_.session=session_;
            data=reinterpret_cast<uint8_t*>(&scene_);
        } else {
            frame_.session=session_;
            data=reinterpret_cast<uint8_t*>(&frame_);
        }
        const auto status=present(context,operation_,data,frameSize_);
        if(status!=SC_OK){if(status!=SC_BUSY || event==SC_LAUNCH)clear();return status;}
        return SC_OK;
    }
public:
    ~Module(){clear();}
    bool active() const {return session_!=0;}
    void reset(){clear();}
    void reconcile(uint32_t current){if(session_ && session_!=current)clear();}
    // Parent cannot fit multiple child executions into one parent event.
    void beginParentEvent() {used_=false;}
    int32_t call(uint32_t op,const uint8_t* data,uint32_t size,uint32_t current,Dispatch present,void* context) {
        reconcile(current);
        if(op==SC_CHILD_CLOSE){if(size)return SC_INVALID;clear();return SC_OK;}
        if(used_ || !current || !present)return SC_BUSY;
        const auto now=Clock::now();
        if(now<next_)return SC_BUSY;
        used_=true;next_=now+std::chrono::milliseconds(40);
        if(op==SC_CHILD_FRAME){
            if(size || !active())return SC_INVALID;
            return event(SC_TIMER,present,context);
        }
        if(op!=SC_CHILD_OPEN || active() || !data || size<=sizeof(sc_child_open) ||
           size>sizeof(sc_child_open)+SC_CHILD_MAX_BYTES)return SC_INVALID;
        sc_child_open head{};
        std::memcpy(&head,data,sizeof(head));
        constexpr uint32_t permissions=SC_CHILD_CANVAS|SC_CHILD_SCENE3D;
        if(head.session!=current || !head.permission || (head.permission&~permissions))return SC_INVALID;
        const auto* source=data+sizeof(head);
        const auto n=size-sizeof(head);
        if(sha256(source,n)!=std::to_array(head.sha256) || !childProfile(source,n))return SC_INVALID;
        bytes_.reset(new(std::nothrow) uint8_t[n]);
        if(!bytes_)return SC_LIMIT;
        std::memcpy(bytes_.get(),source,n);
        if(!guest_.open(bytes_.get(),n,dispatch,this,{128*1024,8*1024,750000,SC_CHILD_MAX_BYTES})){clear();return SC_INVALID;}
        permission_=head.permission;
        session_=current;
        return event(SC_LAUNCH,present,context);
    }
};
}
