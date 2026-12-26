#include "stackchan/speech.hpp"
#include "../../voice/tests/test_ports.hpp"

#include <algorithm>
#include <cassert>
#include <new>
#include <vector>

using namespace stackchan;
using namespace voice;

static bool denyLargeBuffers;

void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept {
    if (denyLargeBuffers && bytes > 32 * 1024)
        return nullptr;
    return ::operator new[](bytes);
}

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

namespace {
std::vector<int16_t> render(std::string_view kana, const SynthesisOptions& options, bool splitBytes = false) {
    speech::FormantTTS tts;
    auto session = std::get<std::unique_ptr<Synthesis>>(tts.open(options));
    std::vector<int16_t> pcm;
    auto status =
        session->output().connect(options.format, {20, 1024}, [&](const int16_t* data, size_t count) {
            pcm.insert(pcm.end(), data, data + count);
            return success();
        });
    assert(status == success());
    if (splitBytes) {
        for (char byte : kana) {
            status = session->write({&byte, 1});
            assert(status == success());
        }
    } else {
        status = session->write(kana);
        assert(status == success());
    }
    status = session->endInput();
    assert(status == success() && !pcm.empty());
    return pcm;
}

void checkClauses() {
    for (auto name : {"male", "female"}) {
        for (uint32_t rate : {16000u, 24000u}) {
            const SynthesisOptions options{name, {rate, 1}};
            const auto first = render("きょうは", options);
            const auto last = render("いいてんき", options);
            const auto joined = render("きょうは、いいてんき。", options);
            const auto fragmented = render("きょうは、、いいてんき。。。", options, true);
            assert(fragmented == joined);
            assert(joined.size() > first.size() + last.size());
            assert(std::equal(first.begin(), first.end(), joined.begin()));
            assert(std::equal(last.rbegin(), last.rend(), joined.rbegin()));
            assert(std::all_of(joined.begin() + first.size(), joined.end() - last.size(),
                               [](int16_t sample) { return sample == 0; }));
        }
    }
    const auto normal = render("すたっくちゃん", {});
    const auto female = render("すたっくちゃん", {"female"});
    const auto lowerRate = render("すたっくちゃん", {"male", {16000, 1}});
    assert(normal.size() == female.size() && normal != female);
    assert(normal.size() * 16000 == lowerRate.size() * 24000);
}
} // namespace

int main() {
    checkClauses();
    SpeakerDevice dev;
    denyLargeBuffers = true;
    const auto exhausted = speech::say({dev}, "あいうえおかきくけこさしすせそたちつてとなにぬね");
    assert(exhausted == Status(Failure::resource_exhausted) && dev.leases == 0 && dev.calls == 0);
    denyLargeBuffers = false;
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
