#pragma once
#include "openai_http.hpp"
#include "stackchan/json_view.hpp"
namespace stackchan::voice {
template <uint32_t MaxAudioBytes = 192000>
class WhisperSTT final : public STT, private Transcription, private AudioSink {
    static_assert(MaxAudioBytes && MaxAudioBytes <= 192000 + 2560);
    Text url;
    static constexpr Text boundary = "StackchanWhisperForm7a54d9fa";
    Text key_, model_, language_;
    Options options_{};
    Http::Request<MaxAudioBytes + 4096> packet_;
    Http http_;
    Http::Chunk<2048> chunk_{};
    web::Buffer<8192> json_, transcript_;
    uint32_t position_{}, bodyStart_{}, waveStart_{}, audioBytes_{};
    bool session_{}, finished_{}, notified_{};
    static Failure failed(Text why) { return {Failure::Code::providerFailed, why}; }
    static bool safeField(Text value) {
        if (!value.data || !value.size || value.size > 128)
            return false;
        for (uint32_t i = 0; i < value.size; ++i)
            if (static_cast<uint8_t>(value.data[i]) < 32)
                return false;
        return true;
    }
    void append(Text value) {
        detail::copy(packet_.data + position_, value.data, value.size);
        position_ += value.size;
    }
    void field(Text name, Text value) {
        append("--");
        append(boundary);
        append("\r\nContent-Disposition: form-data; name=\"");
        append(name);
        append("\"\r\n\r\n");
        append(value);
        append("\r\n");
    }
    void put16(uint32_t offset, uint32_t value) {
        packet_.data[waveStart_ + offset] = value;
        packet_.data[waveStart_ + offset + 1] = value >> 8;
    }
    void put32(uint32_t offset, uint32_t value) {
        put16(offset, value);
        put16(offset + 2, value >> 16);
    }
    void header() {
        auto* wave = packet_.data + waveStart_;
        detail::copy(wave, "RIFF", 4);
        put32(4, 36 + audioBytes_);
        detail::copy(wave + 8, "WAVEfmt ", 8);
        put32(16, 16);
        put16(20, 1);
        put16(22, options_.format.channels);
        put32(24, options_.format.sampleRate);
        put32(28, 2 * options_.format.sampleRate * options_.format.channels);
        put16(32, 2 * options_.format.channels);
        put16(34, 16);
        detail::copy(wave + 36, "data", 4);
        put32(40, audioBytes_);
    }
    AudioSink& input() override { return *this; }
    PcmFormat format() const override { return options_.format; }
    ProviderStatus write(View<int16_t> pcm) override {
        if (!session_ || options_.scope.cancelled())
            return ProviderStatus::err({Failure::Code::cancelled, "Transcription closed"});
        if (finished_ || (pcm.size && !pcm.data) || pcm.size > (MaxAudioBytes - audioBytes_) / 2)
            return ProviderStatus::err({Failure::Code::inputOverrun, "PCM exceeds transcription budget"});
        detail::copy(packet_.data + position_, pcm.data, 2 * pcm.size);
        position_ += 2 * pcm.size;
        audioBytes_ += 2 * pcm.size;
        return ProviderStatus::ok({});
    }
    ProviderStatus finish() override {
        if (!session_ || options_.scope.cancelled())
            return ProviderStatus::err({Failure::Code::cancelled, "Transcription closed"});
        if (finished_)
            return notified_ ? ProviderStatus::ok({}) : ProviderStatus::err(failed("Transcription failed"));
        finished_ = true;
        if (audioBytes_ % (2 * options_.format.channels))
            return ProviderStatus::err(failed("Incomplete interleaved PCM frame"));
        if (audioBytes_) {
            header();
            append("\r\n--");
            append(boundary);
            append("--\r\n");
            packet_.header.body_size = position_ - bodyStart_;
            auto result = stackchan_call(SC_HTTP_OPEN, &packet_, sizeof(packet_.header) + position_);
            const auto auth = packet_.header;
            __builtin_memset(packet_.data + auth.url_size + auth.content_type_size, 0,
                             auth.authorization_size);
            if (result < 0)
                return ProviderStatus::err(failed("Transcription request failed"));
            bool ok = packet_.header.status == 200;
            while (ok) {
                auto read = http_.read(chunk_);
                if (read.isErr()) {
                    ok = false;
                    break;
                }
                if (!read.value().size)
                    break;
                json_.append({reinterpret_cast<const char*>(read.value().data), read.value().size});
                ok = json_.good() && !options_.scope.cancelled();
            }
            if (http_.close().isErr())
                ok = false;
            auto json = json_.text();
            const auto value = JsonView::parse(json.data, json.size).field("text");
            if (!ok || !transcript_.decode(Text{value.data(), uint32_t(value.size())}))
                return ProviderStatus::err(failed("Invalid transcription response"));
        }
        notified_ = true;
        options_.onTranscript({options_.utteranceId, transcript_.text(), true});
        return ProviderStatus::ok({});
    }
    void close() override {
        if (session_) {
            const auto& auth = packet_.header;
            __builtin_memset(packet_.data + auth.url_size + auth.content_type_size, 0,
                             auth.authorization_size);
        }
        session_ = finished_ = notified_ = false;
        position_ = audioBytes_ = 0;
        options_ = {};
        json_.clear();
        transcript_.clear();
    }

  public:
    constexpr explicit WhisperSTT(Text token, Text model = "whisper-1", Text language = "ja",
                                  Text endpoint = "https://api.openai.com/v1/audio/transcriptions")
        : url(endpoint), key_(token), model_(model), language_(language) {}
    ProviderResult<Transcription*> open(const Options& options) override {
        using Open = ProviderResult<Transcription*>;
        if (session_)
            return Open::err({Failure::Code::deviceBusy, "Transcription busy"});
        if (options.scope.cancelled())
            return Open::err({Failure::Code::cancelled, "Transcription cancelled"});
        if (!url.data || !url.size || url.size > 512 || !apiKeyValid(key_) || !safeField(model_) ||
            !safeField(language_))
            return Open::err(failed("Invalid Whisper settings"));
        if (!options.format.channels || options.format.channels > 2 || options.format.sampleRate < 8000 ||
            options.format.sampleRate > 48000)
            return Open::err({Failure::Code::unsupportedCapability, "Unsupported PCM format"});
        options_ = options;
        session_ = true;
        append(url);
        const auto typeStart = position_;
        append("multipart/form-data; boundary=");
        append(boundary);
        const auto authStart = position_;
        append("Bearer ");
        append(key_);
        bodyStart_ = position_;
        packet_.header = {1, url.size, authStart - typeStart, position_ - authStart, 0, 0};
        field("model", model_);
        field("language", language_);
        append("--");
        append(boundary);
        append("\r\nContent-Disposition: form-data; name=\"file\"; filename=\"speak.wav\"\r\nContent-Type: "
               "application/octet-stream\r\n\r\n");
        waveStart_ = position_;
        position_ += 44;
        return Open::ok(this);
    }
};
} // namespace stackchan::voice
