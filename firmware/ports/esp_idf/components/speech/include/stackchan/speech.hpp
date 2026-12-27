#pragma once
#include "stackchan/audio_runtime.hpp"

#include <memory>
#include <string_view>

namespace stackchan::voice {

class AudioSource {
public:
    using Consumer = std::function<Status(const int16_t*, size_t)>;
    explicit AudioSource(PcmFormat format) : format_(format) {}
    PcmFormat format() const { return format_; }
    Status connect(PcmFormat destination, MediaBudget budget, Consumer consume);
    void close();

protected:
    Status offer(const int16_t* samples, size_t count);
    bool connected() const { return bool(consume_); }

private:
    PcmFormat format_;
    size_t samplesPerWrite_ = 0;
    Consumer consume_;
    bool closed_ = false;
};

struct Synthesis {
    virtual AudioSource& output() = 0;
    virtual Status write(std::string_view text) = 0;
    virtual Status flush() = 0;
    virtual Status endInput() = 0;
    virtual void close() = 0;
    virtual ~Synthesis() = default;
};
struct SynthesisOptions {
    std::string_view voice = "default";
    PcmFormat format{24000, 1};
    std::function<bool()> aborted = {};
};
struct TTS {
    virtual Outcome<std::unique_ptr<Synthesis>> open(SynthesisOptions options = {}) = 0;
    virtual ~TTS() = default;
};
}

namespace stackchan::speech {
class FormantTTS final : public voice::TTS {
public:
    voice::Outcome<std::unique_ptr<voice::Synthesis>> open(voice::SynthesisOptions options = {}) override;
};
voice::Status render(voice::Speaker speaker, std::string_view kana, const std::function<bool()>& aborted);
voice::Status say(voice::Speaker speaker, std::string_view kana);
}
