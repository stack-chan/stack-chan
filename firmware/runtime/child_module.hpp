#pragma once
#include "child_sha256.hpp"
#include "child_profile.hpp"
#include "stackchan/child_abi.h"
#include "stackchan/mod_abi.h"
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
    uint32_t session_{}, frameSize_{};
    bool violated_{}, used_{};
    std::unique_ptr<uint8_t[]> bytes_;
    mod_loader::Module guest_;
    Clock::time_point next_{};
    static int32_t dispatch(void* context,uint32_t op,uint8_t* data,uint32_t size) {
        return static_cast<Module*>(context)->stage(op,data,size);
    }
    int32_t deny() { violated_=true; return SC_INVALID; }
    int32_t stage(uint32_t op,const uint8_t* data,uint32_t size) {
        if(op!=SC_MAIN_CANVAS || frameSize_ || size<sizeof(frame_.session)+sizeof(frame_.header) ||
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
        frameSize_=size;
        return SC_OK;
    }
    void clear() {
        guest_.close();
        bytes_.reset();
        session_=frameSize_=0;
        violated_=false;
    }
    int32_t event(uint32_t event,Dispatch present,void* context) {
        frameSize_=0;violated_=false;
        if(!guest_.event(event) || violated_ || !frameSize_) {clear();return SC_INVALID;}
        frame_.session=session_;
        const auto status=present(context,SC_MAIN_CANVAS,reinterpret_cast<uint8_t*>(&frame_),frameSize_);
        if(status!=SC_OK){clear();return status;}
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
        if(head.session!=current || head.permission!=SC_CHILD_CANVAS)return SC_INVALID;
        const auto* source=data+sizeof(head);
        const auto n=size-sizeof(head);
        if(sha256(source,n)!=std::to_array(head.sha256) || !childProfile(source,n))return SC_INVALID;
        bytes_.reset(new(std::nothrow) uint8_t[n]);
        if(!bytes_)return SC_LIMIT;
        std::memcpy(bytes_.get(),source,n);
        if(!guest_.open(bytes_.get(),n,dispatch,this,{128*1024,8*1024,750000,SC_CHILD_MAX_BYTES})){clear();return SC_INVALID;}
        session_=current;
        return event(SC_LAUNCH,present,context);
    }
};
}
