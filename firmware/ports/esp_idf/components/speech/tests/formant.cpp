#include "stackchan/speech.hpp"
#include "../../voice/tests/test_ports.hpp"

#include <algorithm>
#include <cassert>

using namespace stackchan;
using namespace voice;

struct SpeakerDevice : voice::test::Runtime {
    size_t calls = 0;
    std::vector<int16_t> pcm;
    bool fail = false;
    Status write(PcmFormat format, const int16_t* data, size_t count) override {
        assert(leases == 1 && format.sampleRate == 24000 && format.channels == 1);
        assert(count > 0 && count <= 960);
        ++calls;
        if (fail) return Failure::provider_failed;
        pcm.insert(pcm.end(), data, data + count);
        return success();
    }
};

int main() {
    SpeakerDevice dev;
    assert(std::holds_alternative<std::monostate>(speech::say({dev}, "こんにちは。")));
    assert(dev.calls > 1 && dev.leases == 0);
    assert(std::any_of(dev.pcm.begin(), dev.pcm.end(), [](int16_t sample) { return sample != 0; }));
    dev.fail = true;
    assert(std::get<Failure>(speech::say({dev}, "あ")) == Failure::provider_failed && dev.leases == 0);

    speech::FormantTTS tts;
    assert(std::get<Failure>(tts.open({"default", {16000, 2}})) == Failure::unsupported_capability);
    bool aborted = false;
    auto session = std::get<std::unique_ptr<Synthesis>>(tts.open({"female", {16000, 1}, [&] {return aborted;}}));
    size_t samples = 0;
    auto& source = session->output();
    assert(std::holds_alternative<std::monostate>(source.connect(source.format(), {10, 512}, [&](const int16_t*, size_t n) {
        assert(n <= 160);
        samples += n;
        return success();
    })));
    session->write("おは");
    session->write("よう。");
    assert(samples == 0 && std::holds_alternative<std::monostate>(session->flush()) && samples > 0);
    auto first = samples;
    session->write("はい。");
    assert(std::holds_alternative<std::monostate>(session->endInput()) && samples > first);
    assert(std::holds_alternative<std::monostate>(session->endInput()));
    assert(std::get<Failure>(session->write("あ")) == Failure::cancelled);
    session->close();

    aborted = true;
    assert(std::get<Failure>(tts.open({"male", {16000, 1}, [&] {return aborted;}})) == Failure::cancelled);
    auto closed = std::get<std::unique_ptr<Synthesis>>(tts.open());
    assert(std::get<Failure>(closed->write(std::string(4097, 'a'))) == Failure::resource_exhausted);
    closed->close();
    assert(std::get<Failure>(closed->endInput()) == Failure::cancelled);
}
