#pragma once
#include "mod.hpp"
#include "stackchan/child_abi.h"

namespace stackchan {
template<size_t N> struct ChildArtifact {
    static_assert(N>0 && N<=SC_CHILD_MAX_BYTES);
    sc_child_open header{};
    uint8_t binary[N]{};
};
struct ChildCanvas {
    template<size_t N> Status open(MainScreenHandle screen, ChildArtifact<N>& artifact, uint32_t length,
                                   const uint8_t (&digest)[32]) const {
        if(!screen.session || !length || length>N)return Status::err(SC_INVALID);
        artifact.header.session=screen.session;
        artifact.header.permission=SC_CHILD_CANVAS;
        detail::copy(artifact.header.sha256,digest,32);
        return detail::call(SC_CHILD_OPEN,&artifact,sizeof(artifact.header)+length);
    }
    Status frame() const {return detail::call(SC_CHILD_FRAME);}
    Status close() const {return detail::call(SC_CHILD_CLOSE);}
};
}
