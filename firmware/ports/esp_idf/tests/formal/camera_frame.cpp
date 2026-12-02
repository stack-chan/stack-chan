#include "stackchan/mod.hpp"
#include <cassert>

extern unsigned nondet_uint();
using namespace stackchan;

unsigned releases;
bool firstReleaseFails;

extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op == SC_CAMERA_CAPTURE) {
        assert(size == sizeof(sc_camera_frame));
        auto& frame = *static_cast<sc_camera_frame*>(data);
        frame.token = 17;
        frame.length = 2;
        return SC_OK;
    }
    assert(op == SC_CAMERA_RELEASE_FRAME && size == sizeof(uint32_t));
    assert(*static_cast<uint32_t*>(data) == 17);
    ++releases;
    return firstReleaseFails && releases == 1 ? SC_IO : SC_OK;
}

int main() {
    Camera camera;
    auto acquired = camera.capture();
    assert(acquired.isOk());
    auto frame = acquired.value();
    firstReleaseFails = nondet_uint() != 0;
    auto first = frame.close();
    assert(first.isErr() == firstReleaseFails);
    if (firstReleaseFails) {
        assert(frame.info.token == 17 && "Failed close must retain the token for retry");
        auto retried = frame.close();
        assert(retried.isOk());
    }
    assert(frame.info.token == 0);
    auto before = releases;
    auto repeated = frame.close();
    assert(repeated.isOk());
    assert(releases == before && "Closing an already released frame must not call the host");
}
