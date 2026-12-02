#pragma once

#include "stackchan/voice_contracts.hpp"

namespace stackchan::voice {
class WindowsTts final : public TTS, private Synthesis, private AudioSource {
    Text url_;
    Http http_{};
    Http::Request<4096> request_{};
    Http::Chunk<8192> input_{};
    uint8_t text_[3000]{};
    uint32_t length_{}, offset_{}, available_{};
    Scope scope_{};
    bool session_{}, receiving_{}, sealed_{}, failed_{};

    static Failure failure(Text why) { return {Failure::Code::providerFailed,why}; }
    ProviderStatus write(Text part) override {
        if (!session_ || sealed_ || scope_.cancelled())
            return ProviderStatus::err({Failure::Code::cancelled,"Synthesis input closed"});
        if (failed_) return ProviderStatus::err(failure("Synthesis failed"));
        if (receiving_) return ProviderStatus::err({Failure::Code::deviceBusy,"Drain the current segment"});
        if (part.size > sizeof(text_) - length_)
            return ProviderStatus::err({Failure::Code::resourceExhausted,"Text exceeds 3000 UTF-8 bytes"});
        detail::copy(text_ + length_,part.data,part.size);
        length_ += part.size;
        return ProviderStatus::ok({});
    }
    ProviderStatus flush() override {
        if (!session_ || sealed_ || scope_.cancelled()) return ProviderStatus::err({Failure::Code::cancelled,"Synthesis cancelled"});
        if (failed_) return ProviderStatus::err(failure("Synthesis failed"));
        if (receiving_) return ProviderStatus::err({Failure::Code::deviceBusy,"Drain the current segment"});
        if (!length_) return ProviderStatus::ok({});
        auto response = http_.open(request_,Http::Method::post,url_,"text/plain; charset=utf-8",{}, {text_,length_});
        if (response.isErr()) { failed_ = true; return ProviderStatus::err(failure("HTTPS connection")); }
        if (response.value() != 200) {
            http_.close();
            failed_ = true;
            return ProviderStatus::err(failure("Synthesis service response"));
        }
        receiving_ = true;
        length_ = 0;
        return ProviderStatus::ok({});
    }
    ProviderStatus endInput() override {
        if (!session_ || scope_.cancelled()) return ProviderStatus::err({Failure::Code::cancelled,"Synthesis cancelled"});
        if (failed_) return ProviderStatus::err(failure("Synthesis failed"));
        if (length_) {
            auto result = flush();
            if (result.isErr()) return result;
        }
        sealed_ = true;
        return ProviderStatus::ok({});
    }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {16000,1}; }
    ProviderResult<uint32_t> read(int16_t* samples, uint32_t capacity) override {
        using Read = ProviderResult<uint32_t>;
        if (!session_ || scope_.cancelled()) return Read::err({Failure::Code::cancelled,"Synthesis cancelled"});
        if (failed_) return Read::err(failure("Synthesis failed"));
        if (!receiving_) return Read::ok(0);
        if (!samples || !capacity) return Read::err(failure("Empty PCM destination"));
        if (capacity > sizeof(input_.data) / 2) capacity = sizeof(input_.data) / 2;
        auto* dst = reinterpret_cast<uint8_t*>(samples);
        uint32_t copied = 0;
        do {
            if (offset_ == available_) {
                auto bytes = http_.read(input_);
                if (bytes.isErr()) { failed_ = true; return Read::err(failure("HTTPS body read")); }
                available_ = bytes.value().size;
                offset_ = 0;
                if (!available_) {
                    auto closed = http_.close();
                    receiving_ = false;
                    failed_ = copied || closed.isErr();
                    return failed_ ? Read::err(failure("Incomplete PCM response")) : Read::ok(0);
                }
            }
            auto take = available_ - offset_;
            if (take > capacity * 2 - copied) take = capacity * 2 - copied;
            if (take + copied > 1 && (take + copied) % 2) --take;
            detail::copy(dst + copied,input_.data + offset_,take);
            copied += take;
            offset_ += take;
        } while (copied < 2);
        return Read::ok(copied / 2);
    }
    void close() override {
        if (receiving_) http_.close();
        receiving_ = session_ = sealed_ = failed_ = false;
        length_ = available_ = offset_ = 0;
    }
public:
    constexpr explicit WindowsTts(Text url) : url_(url) {}
    Capabilities capabilities() const override { return {Capabilities::Input::segmented, Capabilities::Output::streaming}; }
    ProviderResult<Synthesis*> open(const Options& options) override {
        using Open = ProviderResult<Synthesis*>;
        if (session_) return Open::err({Failure::Code::deviceBusy,"Synthesis already open"});
        if (options.scope.cancelled()) return Open::err({Failure::Code::cancelled,"Synthesis cancelled"});
        if (options.format.sampleRate != 16000 || options.format.channels != 1)
            return Open::err({Failure::Code::unsupportedCapability,"Expected mono 16 kHz PCM"});
        constexpr Text haruka = "Microsoft Haruka Desktop", defaultVoice = "default";
        auto matches = [&](Text name) {
            return options.voice.size == name.size && !__builtin_memcmp(options.voice.data,name.data,name.size);
        };
        if (options.voice.size && !matches(haruka) && !matches(defaultVoice))
            return Open::err({Failure::Code::unsupportedCapability,"Expected Microsoft Haruka Desktop"});
        session_ = true;
        scope_ = options.scope;
        return Open::ok(this);
    }
};
}
