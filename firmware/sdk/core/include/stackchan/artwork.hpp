#pragma once
#include "mod.hpp"
#include "stackchan/artwork_abi.h"
namespace stackchan::media {
class Artwork {
    uint32_t id_{};

  public:
    struct Request {
        uint32_t id{};
        char url[2048]{};
    };
    explicit operator bool() const { return id_ != 0; }
    Status start(Request& request, Text url) {
        if (id_)
            return Status::err(SC_BUSY);
        if (!url.data || !url.size || url.size >= sizeof(request.url))
            return Status::err(SC_INVALID);
        request.id = 0;
        detail::copy(request.url, url.data, url.size);
        auto result = detail::call(SC_ARTWORK_START, &request, sizeof(request.id) + url.size);
        if (result.isOk())
            id_ = request.id;
        return result;
    }
    Result<uint32_t> poll() const {
        sc_artwork_state state{id_, 0};
        return detail::call(SC_ARTWORK_POLL, &state, sizeof(state)).map([&](Unit) { return state.state; });
    }
    Status attach(WidgetHandle target) const {
        return detail::write(SC_ARTWORK_ATTACH, sc_artwork_attach{id_, target.session, target.id, 0});
    }
    void cancel() {
        if (id_)
            detail::write(SC_ARTWORK_CANCEL, id_);
        id_ = 0;
    }
};
} // namespace stackchan::media
