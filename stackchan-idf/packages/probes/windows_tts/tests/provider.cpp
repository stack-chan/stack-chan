#include "stackchan/windows_tts.hpp"
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

using namespace stackchan;
namespace {
std::vector<std::string> requests;
std::vector<uint8_t> response{1,2,3,4};
size_t consumed;
bool connected;
}
extern "C" int32_t stackchan_call(uint32_t op, void* ptr, uint32_t size) {
    auto* data = static_cast<uint8_t*>(ptr);
    if (op == SC_HTTP_OPEN) {
        sc_http_open h;
        std::memcpy(&h,data,sizeof(h));
        assert(!connected && h.method == 1 && h.body_size <= size);
        requests.emplace_back(reinterpret_cast<char*>(data+size-h.body_size),h.body_size);
        connected = true;
        consumed = 0;
        h.status = 200;
        std::memcpy(data,&h,sizeof(h));
    } else if (op == SC_HTTP_READ) {
        assert(connected);
        uint32_t count = consumed < response.size() ? 1 : 0;
        if (count) data[4] = response[consumed++];
        std::memcpy(data,&count,4);
    } else if (op == SC_HTTP_CLOSE) {
        assert(connected);
        connected = false;
    } else return SC_INVALID;
    return SC_OK;
}
int main() {
    voice::WindowsTts provider("https://example.test/synthesize");
    assert(provider.open({"other",{16000,1}}).isErr());
    auto opened = provider.open({"Microsoft Haruka Desktop",{16000,1}});
    assert(opened.isOk() && provider.open({{}, {16000,1}}).isErr());
    auto& session = *opened.value();
    assert(session.flush().isOk() && requests.empty());
    assert(session.write("one").isOk() && session.flush().isOk());
    assert(session.write("busy").isErr());
    int16_t samples[4]{};
    auto& stream = session.output();
    for (auto sample : {0x0201,0x0403}) {
        assert(stream.read(samples,4).value() == 1 && samples[0] == sample);
    }
    assert(stream.read(samples,4).value() == 0 && !connected);
    assert(session.write("tw").isOk() && session.write("o").isOk());
    assert(session.endInput().isOk() && session.endInput().isOk() && session.write("late").isErr());
    response.resize(1);
    assert(stream.read(samples,4).isErr() && !connected && stream.read(samples,4).isErr());
    session.close();
    session.close();
    assert(requests == std::vector<std::string>({"one","two"}));
    bool aborted = false;
    opened = provider.open({"default",{16000,1},{&aborted}});
    assert(opened.isOk());
    aborted = true;
    assert(opened.value()->endInput().isErr());
    opened.value()->close();
}
