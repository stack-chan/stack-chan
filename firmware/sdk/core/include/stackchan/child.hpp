#pragma once
#include "mod.hpp"
#include "scene3d_v2.hpp"
#include "stackchan/child_abi.h"

namespace stackchan {
template<size_t N> struct ChildArtifact {
    static_assert(N>0 && N<=SC_CHILD_MAX_BYTES);
    sc_child_open header{};
    uint8_t binary[N]{};
};
enum class ChildDraw : uint32_t {
    canvas=SC_CHILD_CANVAS,
    scene3d=SC_CHILD_SCENE3D,
    both=SC_CHILD_CANVAS|SC_CHILD_SCENE3D,
    retained=SC_CHILD_RETAINED
};
// Local to a child instance. The host resolves the parent's actual lease after the event.
inline RetainedScene childForeground() { return {SC_SCENE3D_FOREGROUND,1,1}; }
struct ChildCanvas {
    template<size_t N> Status open(MainScreenHandle screen, ChildArtifact<N>& artifact, uint32_t length,
                                   const uint8_t (&digest)[32], ChildDraw permission=ChildDraw::canvas) const {
        if(!screen.session || !length || length>N)return Status::err(SC_INVALID);
        artifact.header.session=screen.session;
        artifact.header.permission=static_cast<uint32_t>(permission);
        detail::copy(artifact.header.sha256,digest,32);
        return detail::call(SC_CHILD_OPEN,&artifact,sizeof(artifact.header)+length);
    }
    Status frame() const {return detail::call(SC_CHILD_FRAME);}
    Status close() const {return detail::call(SC_CHILD_CLOSE);}
};
}
