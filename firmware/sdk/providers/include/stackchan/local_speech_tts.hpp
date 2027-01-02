#pragma once
#include "stackchan/local_speech.hpp"
#include "stackchan/voice_contracts.hpp"

namespace stackchan::voice {
class LocalSpeechTTS final : public TTS, private Synthesis, private AudioSource {
    LocalSpeech speech_;
    LocalSpeech::Preset preset_;
    uint16_t speed_;
    uint8_t voice_;
    Scope scope_{};
    bool active_{}, sealed_{}, rendering_{};
    char pending_[SC_AUDIO_SAY_MAX_BYTES]{};
    uint32_t length_{};
    static Failure error(sc_status status) {
        using Code = Failure::Code;
        switch (status) {
        case SC_BUSY: return {Code::deviceBusy, "local speech pending or busy"};
        case SC_INVALID: case SC_UNAVAILABLE: return {Code::unsupportedCapability, "local speech unavailable or invalid"};
        case SC_LIMIT: return {Code::resourceExhausted, "local speech limit"};
        default: return {Code::providerFailed, "local speech failed"};
        }
    }
    static Failure cancelled() { return {Failure::Code::cancelled, "local speech closed"}; }
    bool running() const { return active_ && !scope_.cancelled(); }
    ProviderStatus startSegment() {
        if (!length_) return ProviderStatus::ok({});
        uint32_t bytes = length_ > SC_LOCAL_SPEECH_MAX_TEXT ? uint32_t(SC_LOCAL_SPEECH_MAX_TEXT) : length_;
        if (bytes < length_)
            while (bytes && (static_cast<unsigned char>(pending_[bytes]) & 0xc0) == 0x80) --bytes;
        if (!bytes) return ProviderStatus::err(error(SC_INVALID));
        const auto status = speech_.start(preset_, {pending_, bytes}, voice_, speed_);
        if (status.isErr()) return ProviderStatus::err(error(status.error()));
        rendering_ = true;
        length_ -= bytes;
        for (uint32_t i = 0; i < length_; ++i) pending_[i] = pending_[bytes+i];
        return ProviderStatus::ok({});
    }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {SC_LOCAL_SPEECH_RATE, 1}; }
    ProviderStatus write(Text part) override {
        if (!running() || sealed_) return ProviderStatus::err(cancelled());
        if (part.size > sizeof(pending_) - length_) return ProviderStatus::err(error(SC_LIMIT));
        if (part.size && !part.data) return ProviderStatus::err(error(SC_INVALID));
        for (uint32_t i = 0; i < part.size; ++i)
            if (!part.data[i]) return ProviderStatus::err(error(SC_INVALID));
        detail::copy(pending_ + length_, part.data, part.size);
        length_ += part.size;
        return ProviderStatus::ok({});
    }
    ProviderStatus flush() override {
        if (!running() || sealed_) return ProviderStatus::err(cancelled());
        if (rendering_) return ProviderStatus::err(error(SC_BUSY));
        return startSegment();
    }
    ProviderStatus endInput() override {
        if (!running() || sealed_) return ProviderStatus::err(cancelled());
        auto status = rendering_ ? ProviderStatus::ok({}) : startSegment();
        if (status.isOk()) sealed_ = true;
        return status;
    }
    ProviderResult<uint32_t> read(int16_t* pcm, uint32_t capacity) override {
        using Read = ProviderResult<uint32_t>;
        if (!running()) { close(); return Read::err(cancelled()); }
        if (!pcm || !capacity) return Read::err(error(SC_INVALID));
        if (rendering_) {
            const auto result = speech_.poll(pcm, capacity > SC_LOCAL_SPEECH_CHUNK ? uint32_t(SC_LOCAL_SPEECH_CHUNK) : capacity);
            if (result.isErr()) { const auto failure = error(result.error()); close(); return Read::err(failure); }
            const auto chunk = result.value();
            if (chunk.kind == LocalSpeech::Poll::pending) return Read::err(error(SC_BUSY));
            if (chunk.kind == LocalSpeech::Poll::samples) return Read::ok(chunk.count);
            speech_.close();
            rendering_ = false;
        }
        if (sealed_ && length_) {
            const auto started = startSegment();
            if (started.isErr()) {
                const auto failure = started.error();
                close();
                return Read::err(failure.code == Failure::Code::deviceBusy
                                     ? Failure{Failure::Code::providerFailed, "local speech engine ownership lost"}
                                     : failure);
            }
            return Read::err(error(SC_BUSY));
        }
        return sealed_ ? Read::ok(0) : Read::err(error(SC_BUSY));
    }
    void close() override {
        speech_.close();
        active_ = sealed_ = rendering_ = false;
        length_ = 0;
    }
public:
    explicit constexpr LocalSpeechTTS(LocalSpeech::Preset preset = LocalSpeech::Preset::komeMin,
                                      uint8_t voice = 0xff, uint16_t speedPercent = 100)
        : preset_(preset), speed_(speedPercent), voice_(voice == 0xff ? (preset == LocalSpeech::Preset::mame ? 1 : 0) : voice) {}
    ~LocalSpeechTTS() { close(); }
    Capabilities capabilities() const override { return {Capabilities::Input::segmented, Capabilities::Output::streaming}; }
    ProviderResult<Synthesis*> open(const Options& options) override {
        using Open = ProviderResult<Synthesis*>;
        if (options.scope.cancelled()) return Open::err(cancelled());
        if (active_) return Open::err(error(SC_BUSY));
        if (options.format.sampleRate != SC_LOCAL_SPEECH_RATE || options.format.channels != 1 ||
            speed_ < 25 || speed_ > 400 || voice_ > (preset_ == LocalSpeech::Preset::mame ? 3 : 0))
            return Open::err(error(SC_INVALID));
        const auto voice = options.voice;
        constexpr char defaultVoice[] = "default";
        if (voice.size) {
            if (!voice.data || voice.size != sizeof(defaultVoice) - 1) return Open::err(error(SC_INVALID));
            for (uint32_t i = 0; i < voice.size; ++i)
                if (voice.data[i] != defaultVoice[i]) return Open::err(error(SC_INVALID));
        }
        scope_ = options.scope;
        active_ = true;
        return Open::ok(this);
    }
};
}
