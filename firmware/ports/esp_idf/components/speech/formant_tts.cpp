#include "stackchan/speech.hpp"

#include "jtts/jtts.hpp"
#include "jtts/utf8.hpp"

#include <algorithm>
#include <new>
#include <optional>
#include <span>

namespace stackchan::voice {
Status AudioSource::connect(PcmFormat destination, MediaBudget budget, Consumer consume) {
    if (closed_) return Failure::cancelled;
    if (consume_) return Failure::device_busy;
    if (!consume || destination.channels != format_.channels || destination.sampleRate != format_.sampleRate)
        return Failure::unsupported_capability;
    const auto limit = capacity(budget, format_);
    if (const auto* failure = std::get_if<Failure>(&limit)) return *failure;
    consume_ = std::move(consume);
    samplesPerWrite_ = std::get<size_t>(limit) / sizeof(int16_t);
    return success();
}
Status AudioSource::offer(const int16_t* samples, size_t count) {
    if (!consume_) return Failure::cancelled;
    auto consume = consume_;
    while (count) {
        if (closed_) return Failure::cancelled;
        const size_t size = std::min(count, samplesPerWrite_);
        auto result = consume(samples, size);
        if (std::holds_alternative<Failure>(result)) return result;
        if (closed_) return Failure::cancelled;
        count -= size;
        samples += size;
    }
    return success();
}
void AudioSource::close() { closed_ = true; consume_ = {}; }
}

namespace stackchan::speech {
using namespace voice;
namespace {
class FormantSession final : public Synthesis, private AudioSource {
  public:
    FormantSession(SynthesisOptions options, jtts::Voice voice)
        : AudioSource(options.format), synth_{options.format.sampleRate, voice},
          aborted_(std::move(options.aborted)) {}
    AudioSource& output() override { return *this; }
    Status write(std::string_view text) override {
        if (failure_) return *failure_;
        if (sealed_ || cancelled()) return Failure::cancelled;
        if (flushing_) return Failure::device_busy;
        if (text.find('\0') != text.npos) return Failure::unsupported_capability;
        if (text.size() > maxPendingBytes - pending_.size()) return Failure::resource_exhausted;
        pending_.append(text);
        return success();
    }
    Status flush() override {
        if (failure_) return *failure_;
        if (sealed_ || cancelled()) return Failure::cancelled;
        if (flushing_) return Failure::device_busy;
        if (pending_.empty()) return success();
        if (!connected()) return Failure::unsupported_capability;
        auto kana = jtts::decode_utf8(pending_);
        pending_.clear();
        if (kana.empty()) return fail(Failure::unsupported_capability);

        flushing_ = true;
        // jtts owns one clause of PCM at a time. Limit punctuation-free input
        // before synthesis so provider scratch stays bounded as well as the link.
        for (size_t offset = 0; offset < kana.size();) {
            size_t size = std::min(maxClauseChars, kana.size() - offset);
            auto part = std::u32string_view(kana).substr(offset, size);
            const auto pause = part.find_last_of(U"。、！？");
            if (size < kana.size() - offset && pause != part.npos) size = pause + 1;
            if (cancelled()) return fail(Failure::cancelled);
            Status delivered = success();
            auto rendered = jtts::synthesize_stream(
                part.substr(0, size),
                [&](std::span<const int16_t> pcm) {
                    delivered = cancelled() ? Status(Failure::cancelled) : offer(pcm.data(), pcm.size());
                    return std::holds_alternative<std::monostate>(delivered);
                },
                synth_);
            if (auto* error = std::get_if<Failure>(&delivered)) return fail(*error);
            if (rendered == jtts::StreamResult::OutOfMemory)
                return fail(Failure::resource_exhausted);
            if (rendered != jtts::StreamResult::Complete)
                return fail(Failure::unsupported_capability);
            offset += size;
        }
        flushing_ = false;
        return success();
    }
    Status endInput() override {
        if (sealed_) return ending_;
        if (flushing_) return Failure::device_busy;
        ending_ = flush();
        sealed_ = true;
        AudioSource::close();
        return ending_;
    }
    void close() override {
        if (!sealed_) ending_ = Failure::cancelled;
        sealed_ = true;
        pending_.clear();
        AudioSource::close();
    }

private:
    static constexpr size_t maxPendingBytes = 4096;
    static constexpr size_t maxClauseChars = 24;
    bool cancelled() const { return sealed_ || (aborted_ && aborted_()); }
    Status fail(Failure error) {
        flushing_ = false;
        failure_ = error;
        AudioSource::close();
        return error;
    }
    jtts::Options synth_;
    std::function<bool()> aborted_;
    std::string pending_;
    std::optional<Failure> failure_;
    bool sealed_ = false, flushing_ = false;
    Status ending_ = success();
};
}

Outcome<std::unique_ptr<Synthesis>> FormantTTS::open(SynthesisOptions options) {
    if (options.aborted && options.aborted()) return Failure::cancelled;
    if (options.format.channels != 1 || (options.format.sampleRate != 16000 && options.format.sampleRate != 24000))
        return Failure::unsupported_capability;
    auto selected = jtts::Voice::Male;
    if (options.voice == "female") selected = jtts::Voice::Female;
    else if (options.voice != "default" && options.voice != "male") return Failure::unsupported_capability;
    auto session = std::unique_ptr<Synthesis>(new (std::nothrow) FormantSession(std::move(options), selected));
    if (!session) return Failure::resource_exhausted;
    return session;
}

Status render(Speaker speaker, std::string_view kana, const std::function<bool()>& aborted) {
    FormantTTS tts;
    SynthesisOptions options{};
    options.aborted = aborted;
    auto opened = tts.open(std::move(options));
    if (auto* error = std::get_if<Failure>(&opened)) return *error;
    auto& session = *std::get<std::unique_ptr<Synthesis>>(opened);
    const auto format = session.output().format();
    auto status = session.output().connect(format, {40, 2048}, [&](const int16_t* samples, size_t count) {
        if (aborted && aborted())
            return Status(Failure::cancelled);
        return speaker.write(format, samples, count);
    });
    if (std::holds_alternative<std::monostate>(status)) status = session.write(kana);
    if (std::holds_alternative<std::monostate>(status)) status = session.endInput();
    session.close();
    return status;
}

Status say(Speaker speaker, std::string_view kana) {
    auto acquired = speaker.runtime.acquire({40, 2048});
    if (std::holds_alternative<Failure>(acquired))
        return acquired;
    auto result = render(speaker, kana, {});
    auto released = speaker.runtime.release();
    return std::holds_alternative<std::monostate>(result) ? released : result;
}
}
