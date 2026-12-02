#pragma once
#include "openai_http.hpp"
#include "stackchan/http_pcm_body.hpp"

namespace stackchan::voice {
class OpenAISpeechTTS final : public TTS, private Synthesis, private AudioSource {
    Text key_, model_, endpoint_, voice_{};
    Http http_;
    HttpPcmBody body_;
    web::Buffer<12288> text_;
    web::Buffer<25088> json_;
    Http::Request<27520> request_;
    Scope scope_{};
    uint32_t units_{};
    bool session_{}, streaming_{}, sealed_{}, failed_{};
    static Failure error(Text why) { return {Failure::Code::providerFailed, why}; }
    static Failure cancelled() { return {Failure::Code::cancelled, "Synthesis closed"}; }
    ProviderStatus write(Text part) override {
        if (!session_ || sealed_ || scope_.cancelled())
            return ProviderStatus::err(cancelled());
        if (failed_)
            return ProviderStatus::err(error("Speech request failed"));
        const auto count = textUnits(part);
        if (count > 4096 - units_)
            return ProviderStatus::err({Failure::Code::resourceExhausted, "Speech input limit"});
        text_.append(part);
        units_ += count;
        return ProviderStatus::ok({});
    }
    ProviderStatus send() {
        if (!units_)
            return ProviderStatus::ok({});
        json_.clear();
        json_.append(R"({"model":)");
        json_.quote(model_);
        json_.append(R"(,"voice":)");
        json_.quote(voice_);
        json_.append(R"(,"input":)");
        json_.quote(text_.text());
        json_.append(R"(,"response_format":"pcm"})");
        if (!json_.good())
            return ProviderStatus::err({Failure::Code::resourceExhausted, "Speech request too large"});
        const auto json = json_.text();
        auto opened = openAiPost(request_, endpoint_, key_, "application/json",
                                 {reinterpret_cast<const uint8_t*>(json.data), json.size});
        if (opened.isErr() || opened.value() != 200) {
            if (opened.isOk())
                http_.close();
            failed_ = true;
            return ProviderStatus::err(error("Speech HTTP request failed"));
        }
        streaming_ = true;
        body_.reset();
        units_ = 0;
        text_.clear();
        return ProviderStatus::ok({});
    }
    ProviderStatus flush() override {
        if (!session_ || sealed_ || scope_.cancelled())
            return ProviderStatus::err(cancelled());
        if (failed_)
            return ProviderStatus::err(error("Speech request failed"));
        if (streaming_)
            return ProviderStatus::err({Failure::Code::deviceBusy, "Drain current segment"});
        return send();
    }
    ProviderStatus endInput() override {
        if (!session_ || scope_.cancelled())
            return ProviderStatus::err(cancelled());
        if (failed_)
            return ProviderStatus::err(error("Speech request failed"));
        sealed_ = true;
        return streaming_ ? ProviderStatus::ok({}) : send();
    }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {24000, 1}; }
    ProviderResult<uint32_t> read(int16_t* samples, uint32_t n) override {
        using Read = ProviderResult<uint32_t>;
        if (!session_ || scope_.cancelled())
            return Read::err(cancelled());
        if (failed_)
            return Read::err(error("Speech stream failed"));
        while (streaming_) {
            auto got = body_.read(http_, samples, n);
            if (got.isOk() && got.value())
                return Read::ok(got.value());
            auto closed = http_.close();
            streaming_ = false;
            if (got.isErr() || closed.isErr()) {
                failed_ = true;
                return Read::err(error("Incomplete speech PCM stream"));
            }
            if (sealed_ && units_) {
                auto next = send();
                if (next.isErr())
                    return Read::err(next.error());
            }
        }
        return Read::ok(0);
    }
    void close() override {
        if (streaming_)
            http_.close();
        body_.reset();
        scope_ = {};
        units_ = 0;
        text_.clear();
        session_ = streaming_ = sealed_ = failed_ = false;
    }

  public:
    constexpr OpenAISpeechTTS(Text apiKey, Text model = "tts-1",
                              Text endpoint = "https://api.openai.com/v1/audio/speech")
        : key_(apiKey), model_(model), endpoint_(endpoint), request_{} {}
    Capabilities capabilities() const override {
        return {Capabilities::Input::segmented, Capabilities::Output::streaming};
    }
    ProviderResult<Synthesis*> open(const Options& options) override {
        using Open = ProviderResult<Synthesis*>;
        if (session_)
            return Open::err({Failure::Code::deviceBusy, "Synthesis busy"});
        if (options.scope.cancelled())
            return Open::err(cancelled());
        if (!apiKeyValid(key_) || !model_.size || !model_.data)
            return Open::err(error("Invalid speech configuration"));
        if (options.format.sampleRate != 24000 || options.format.channels != 1)
            return Open::err({Failure::Code::unsupportedCapability, "Expected mono 24 kHz PCM"});
        voice_ = options.voice.size ? options.voice : Text("alloy");
        if (!voice_.data)
            return Open::err(error("Invalid voice"));
        scope_ = options.scope;
        session_ = true;
        return Open::ok(this);
    }
};
} // namespace stackchan::voice
