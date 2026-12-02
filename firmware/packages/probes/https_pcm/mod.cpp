#include "player.hpp"

#ifndef STACKCHAN_PCM_ORIGIN
#error "Build with packages/probes/https_pcm/build.py --origin https://HOST:PORT"
#endif

namespace {
using namespace stackchan;
static_assert(__builtin_strncmp(STACKCHAN_PCM_ORIGIN, "https://", 8) == 0);
struct Fixture {
    static constexpr uint32_t maxBytes = 96000;
    Http::Request<512> request{};
    Status open() {
        auto opened = Http{}.open(request,Http::Method::get,STACKCHAN_PCM_ORIGIN "/pcm");
        if (opened.isErr()) return Status::err(opened.error());
        if (opened.value() == 200) return Status::ok({});
        Http{}.close();
        return Status::err(SC_IO);
    }
    Result<Bytes> read(Http::Chunk<8192>& chunk) { return Http{}.read(chunk); }
    bool complete(uint32_t bytes) const { return bytes == maxBytes; }
    Status close() { return Http{}.close(); }
};
Fixture source;
streaming::Player<Fixture> player(source,STACKCHAN_PCM_ORIGIN "/report");
}
STACKCHAN_MOD(stackchan::streaming::mod<player>)
