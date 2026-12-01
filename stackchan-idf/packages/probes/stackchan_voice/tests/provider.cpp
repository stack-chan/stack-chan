#include "stackchan/stackchan_voice_tts.hpp"
#include "stackchan_koe.hpp"
#include <algorithm>
#include <cassert>
#include <vector>

KoeSynth host;
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    auto* bytes = static_cast<uint8_t*>(data);
    if (op == SC_KOE_TEXT || op == SC_KOE_START) return host.start(bytes, size, op == SC_KOE_TEXT);
    if (op == SC_KOE_READ24) return host.read24(bytes, size);
    if (op == SC_KOE_READ) return host.read(bytes, size);
    if (op == SC_KOE_CLOSE) { host.close(); return SC_OK; }
    return SC_INVALID;
}
using namespace stackchan;
using namespace stackchan::voice;

std::vector<int16_t> render(StackchanVoiceTTS& tts, uint32_t block, bool koe) {
    bool cancelled = false;
    const TTS::Options options{"normal", {24000,1}, {&cancelled}};
    auto opened = koe ? tts.openKoe(options) : tts.open(options);
    assert(opened.isOk() && tts.open(options).isErr());
    auto* session = opened.value();
    assert(session->write(koe ? Text("konnichiwa") : Text("今日は晴れです。")).isOk());
    assert(session->endInput().isOk());
    assert(session->write("x").isErr());
    std::vector<int16_t> pcm, chunk(block);
    for (;;) {
        auto n = session->output().read(chunk.data(), block);
        assert(n.isOk() && n.value() <= block);
        if (!n.value()) break;
        pcm.insert(pcm.end(), chunk.begin(), chunk.begin() + n.value());
        assert(pcm.size() < 24000 * 20);
    }
    cancelled = true;
    assert(session->output().read(chunk.data(), block).isErr());
    session->close();
    assert(std::any_of(pcm.begin(), pcm.end(), [](auto sample) { return sample > 200; }));
    return pcm;
}
int main() {
    StackchanVoiceTTS tts;
    assert(tts.open({"unknown", {24000,1}}).isErr());
    assert(tts.open({"cute", {16000,1}}).isErr());
    assert(render(tts, 17, false) == render(tts, 768, false));
    assert(render(tts, 1, true) == render(tts, 511, true));
}
