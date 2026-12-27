#pragma once
#include "mod.hpp"
#include "stackchan/media_url.hpp"

namespace stackchan::media {
class Get {
    Url effective_{};
    unsigned hops_{};
    bool (*accept_)(Text){};

  public:
    using Accept = bool (*)(Text);
    constexpr Get() = default;
    constexpr explicit Get(Accept accept) : accept_(accept) {}
    void reset() { effective_.size = hops_ = 0; }
    Text current(Text initial) const {
        return effective_.size ? Text{effective_.bytes, unsigned(effective_.size)} : initial;
    }
    template <size_t N> Result<int32_t> openHop(Http& http, Http::Request<N>& request, Text initial) {
        if (!hops_) {
            effective_.size = 0;
            if (!initial.data)
                return Result<int32_t>::err(SC_INVALID);
            const unsigned prefix = initial.size >= 8 && !__builtin_memcmp(initial.data, "https://", 8)  ? 8
                                    : initial.size >= 7 && !__builtin_memcmp(initial.data, "http://", 7) ? 7
                                                                                                         : 0;
            if (!prefix || initial.size <= prefix || initial.size >= Url::capacity)
                return Result<int32_t>::err(SC_INVALID);
            bool authority = true;
            for (unsigned i = prefix; i < initial.size; ++i) {
                const auto c = static_cast<unsigned char>(initial.data[i]);
                if (c == '#') {
                    initial.size = i;
                    break;
                }
                if (c == '/' || c == '?') {
                    if (i == prefix)
                        return Result<int32_t>::err(SC_INVALID);
                    authority = false;
                }
                if (c <= 32 || c == '\\' || (authority && c == '@'))
                    return Result<int32_t>::err(SC_INVALID);
            }
            if (initial.size == prefix)
                return Result<int32_t>::err(SC_INVALID);
        }
        auto destination = current(initial);
        if (accept_ && !accept_(destination))
            return Result<int32_t>::err(SC_INVALID);
        auto opened = http.open(request, Http::Method::get, destination);
        if (opened.isErr() || !isRedirect(opened.value()))
            return opened;
        Status target = Status::err(SC_IO);
        if (hops_ < 5) {
            auto op = http.channel == Http::Channel::primary ? SC_HTTP_REDIRECT_TARGET
                                                             : SC_HTTP_SECONDARY_REDIRECT_TARGET;
            target = detail::call(op, effective_.bytes, sizeof(effective_.bytes));
        }
        auto closed = http.close();
        if (closed.isErr())
            return Result<int32_t>::err(closed.error());
        if (target.isErr())
            return Result<int32_t>::err(SC_IO);
        effective_.size = 0;
        while (effective_.size < sizeof(effective_.bytes) && effective_.bytes[effective_.size])
            ++effective_.size;
        if (!effective_.size || effective_.size == sizeof(effective_.bytes))
            return Result<int32_t>::err(SC_IO);
        ++hops_;
        return Result<int32_t>::ok(0);
    }
};
} // namespace stackchan::media
