#pragma once
#include "koe.hpp"
#include "stackchan/voice_contracts.hpp"

namespace stackchan::voice {
class StackchanVoiceTTS final : public TTS, private Synthesis, private AudioSource {
    StackchanVoice synth_;
    Scope scope_{};
    uint16_t speed_;
    bool defaultCute_, cute_{}, koe_{}, active_{}, sealed_{}, rendering_{};
    char pending_[SC_KOE_MAX_TEXT];
    uint32_t length_{};
    static Failure failure(sc_status code) {
        using Code = Failure::Code;
        switch (code) {
        case SC_INVALID: return {Code::unsupportedCapability, "invalid StackchanVoice input"};
        case SC_BUSY: return {Code::deviceBusy, "StackchanVoice is busy"};
        case SC_LIMIT: return {Code::resourceExhausted, "StackchanVoice buffer full"};
        default: return {Code::providerFailed, "StackchanVoice synthesis failed"};
        }
    }
    static Failure cancelled() { return {Failure::Code::cancelled, "StackchanVoice session closed"}; }
    static bool equal(Text a, Text b) {
        if (a.size != b.size || (a.size && !a.data)) return false;
        for (uint32_t i = 0; i < a.size; ++i) if (a.data[i] != b.data[i]) return false;
        return true;
    }
    ProviderResult<Synthesis*> openSession(const Options& options, bool koe) {
        using Open = ProviderResult<Synthesis*>;
        if (options.scope.cancelled()) return Open::err(cancelled());
        if (active_) return Open::err(failure(SC_BUSY));
        if (!speed_ || options.format.sampleRate != 24000 || options.format.channels != 1)
            return Open::err(failure(SC_INVALID));
        if (!options.voice.size || equal(options.voice, "default")) cute_ = defaultCute_;
        else if (equal(options.voice, "normal")) cute_ = false;
        else if (equal(options.voice, "cute")) cute_ = true;
        else return Open::err(failure(SC_INVALID));
        active_ = true;
        koe_ = koe;
        scope_ = options.scope;
        return Open::ok(this);
    }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {24000, 1}; }
    ProviderStatus write(Text part) override {
        if (!active_ || scope_.cancelled() || sealed_) return ProviderStatus::err(cancelled());
        if (part.size > sizeof(pending_) - length_) return ProviderStatus::err(failure(SC_LIMIT));
        if (part.size && !part.data) return ProviderStatus::err(failure(SC_INVALID));
        for (uint32_t i = 0; i < part.size; ++i)
            if (!part.data[i]) return ProviderStatus::err(failure(SC_INVALID));
        detail::copy(pending_ + length_, part.data, part.size);
        length_ += part.size;
        return ProviderStatus::ok({});
    }
    ProviderStatus startSegment() {
        if (!length_) return ProviderStatus::ok({});
        const Text part{pending_, length_};
        auto status = koe_ ? synth_.setKoe(part, speed_, cute_) : synth_.say(part, speed_, cute_);
        if (status.isErr()) return ProviderStatus::err(failure(status.error()));
        length_ = 0;
        rendering_ = true;
        return ProviderStatus::ok({});
    }
    ProviderStatus flush() override {
        if (!active_ || sealed_ || scope_.cancelled()) return ProviderStatus::err(cancelled());
        if (rendering_) return ProviderStatus::err(failure(SC_BUSY));
        return startSegment();
    }
    ProviderStatus endInput() override {
        if (!active_ || scope_.cancelled()) return ProviderStatus::err(cancelled());
        auto ready = rendering_ ? ProviderStatus::ok({}) : startSegment();
        if (ready.isOk()) sealed_ = true;
        return ready;
    }
    ProviderResult<uint32_t> read(int16_t* samples, uint32_t cap) override {
        using Read = ProviderResult<uint32_t>;
        if (!active_ || scope_.cancelled()) return Read::err(cancelled());
        if (!samples || !cap) return Read::err(failure(SC_INVALID));
        while (rendering_) {
            auto next = synth_.read24(samples, cap);
            if (next.isErr()) return Read::err(failure(next.error()));
            if (next.value()) return Read::ok(next.value());
            synth_.close();
            rendering_ = false;
            if (sealed_ && length_) {
                auto started = startSegment();
                if (started.isErr()) return Read::err(started.error());
            }
        }
        return Read::ok(0);
    }
    void close() override {
        if (rendering_) synth_.close();
        active_ = rendering_ = sealed_ = false;
        length_ = 0;
    }
public:
    constexpr StackchanVoiceTTS(uint16_t speed = 100, bool cute = false)
        : speed_(speed), defaultCute_(cute), pending_{} {}
    Capabilities capabilities() const override { return {Capabilities::Input::segmented, Capabilities::Output::streaming}; }
    ProviderResult<Synthesis*> open(const Options& options) override { return openSession(options, false); }
    ProviderResult<Synthesis*> openKoe(const Options& options) { return openSession(options, true); }
};
}
