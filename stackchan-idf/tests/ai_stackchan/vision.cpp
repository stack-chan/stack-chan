#include "stackchan/vision.hpp"
#include <cassert>
#include <cstring>
#include <string_view>

using namespace stackchan;
using namespace stackchan::voice;
static unsigned fault, acquired, released;
static bool aborted;
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t) {
    if (op == SC_CAMERA_CAPTURE) {
        auto& f = *static_cast<sc_camera_frame*>(data);
        assert(f.options.width == 176 && f.options.height == 144 && f.options.format == SC_CAMERA_JPEG);
        if (fault == 1)
            return SC_BUSY;
        f.token = ++acquired;
        f.length = 3000;
        return SC_OK;
    }
    if (op == SC_CAMERA_READ) {
        auto& chunk = *static_cast<Camera::Frame::Chunk<2048>*>(data);
        if (fault == 2)
            return SC_IO;
        if (fault == 3)
            aborted = true;
        assert(chunk.header.token == acquired && released < acquired);
        auto& n = chunk.header.length;
        if (n > 3000 - chunk.header.offset)
            n = 3000 - chunk.header.offset;
        std::memset(chunk.bytes, chunk.header.offset ? 0xd9 : 0xff, n);
        return SC_OK;
    }
    assert(op == SC_CAMERA_RELEASE_FRAME);
    if (fault == 6)
        return SC_IO;
    assert(*static_cast<uint32_t*>(data) == acquired);
    ++released;
    return SC_OK;
}
struct Model final : LLM {
    OutputContent part{OutputContent::Type::outputText, "a red object"};
    OutputItem item{OutputMessage{"m", Phase::finalAnswer, {&part, 1}}};
    Capabilities capabilities() const override { return {true, true}; }
    ProviderResult<ModelResponse> createResponse(const ResponseRequest& r, const AgentOptions&) override {
        assert(r.input.size == 1 && !r.tools.size && !r.instructions.size);
        const auto& c = r.input.data[0].input.content;
        assert(c.size == 2 && std::string_view(c.data[0].text.data, c.data[0].text.size) == "What is it?");
        auto image = c.data[1].image;
        assert(image.size == 3000 && image.data[0] == 0xff && image.data[2999] == 0xd9 &&
               acquired > released);
        if (fault == 4)
            return ProviderResult<ModelResponse>::err({Failure::Code::providerFailed, "network"});
        return ProviderResult<ModelResponse>::ok(
            {"r",
             fault == 5 ? ModelResponse::Status::incomplete : ModelResponse::Status::completed,
             {&item, 1}});
    }
};
int main() {
    Vision<> vision;
    Camera camera;
    Model model;
    for (unsigned i = 0; i < 7; ++i) {
        fault = i;
        aborted = false;
        auto r = vision.observe(camera, model, "What is it?", {&aborted}, [] { return 72; });
        if (i == 0) {
            assert(r.isOk() && r.value().capturedAtMs == 72);
            assert(std::string_view(r.value().text.data, r.value().text.size) == "a red object");
        } else
            assert(r.isErr());
        if (i == 6) {
            assert(acquired == released + 1);
            fault = 0;
            assert(vision.close().isOk());
        }
        assert(acquired == released);
    }
}
