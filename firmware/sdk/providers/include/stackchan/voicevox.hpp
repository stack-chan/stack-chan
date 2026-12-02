#pragma once

#include "stackchan/voice_contracts.hpp"

namespace stackchan::voicevox {
namespace detail {
using stackchan::detail::copy;
template<size_t N> struct Buffer {
    char bytes[N];
    uint32_t used = 0;
    bool append(Text text) {
        if (text.size > N - used) return false;
        if (text.size) copy(bytes + used, text.data, text.size);
        used += text.size;
        return true;
    }
    bool speaker(uint32_t id) {
        char digits[10];
        size_t n = 0;
        do { digits[n++] = char('0' + id % 10); id /= 10; } while (id);
        if (n > N - used) return false;
        while (n) bytes[used++] = digits[--n];
        return true;
    }
    bool escaped(Text text) {
        constexpr char digit[] = "0123456789ABCDEF";
        for (uint32_t i = 0; i < text.size; ++i) {
            auto c = static_cast<uint8_t>(text.data[i]);
            bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                         c == '-' || c == '_' || c == '.' || c == '~';
            if (plain) {
                if (used == N) return false;
                bytes[used++] = char(c);
            } else {
                if (N - used < 3) return false;
                bytes[used++] = '%';
                bytes[used++] = digit[c >> 4];
                bytes[used++] = digit[c & 15];
            }
        }
        return true;
    }
    Text view() const { return {bytes, used}; }
};

inline uint16_t le16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
inline uint32_t le32(const uint8_t* p) { return uint32_t(le16(p)) | uint32_t(le16(p + 2)) << 16; }
inline bool tag(const uint8_t* p, const char (&name)[5]) {
    return p[0] == name[0] && p[1] == name[1] && p[2] == name[2] && p[3] == name[3];
}

class Reader {
    Http http_{};
    Http::Chunk<2048> chunk_{};
    uint32_t pos_ = 0, size_ = 0;
public:
    void reset() { pos_ = size_ = 0; }
    Result<uint32_t> available() {
        if (pos_ == size_) {
            auto chunk = http_.read(chunk_);
            if (chunk.isErr()) return Result<uint32_t>::err(chunk.error());
            size_ = chunk.value().size;
            pos_ = 0;
        }
        return Result<uint32_t>::ok(size_ - pos_);
    }
    Status take(uint8_t* destination, uint32_t count) {
        while (count) {
            auto availableBytes = available();
            if (availableBytes.isErr()) return Status::err(availableBytes.error());
            auto n = availableBytes.value();
            if (!n) return Status::err(SC_INVALID);
            if (n > count) n = count;
            if (destination) {
                copy(destination, chunk_.data + pos_, n);
                destination += n;
            }
            pos_ += n;
            count -= n;
        }
        return Status::ok({});
    }
};

class WaveReader {
    Reader input_;
    uint32_t riffLeft_ = 0, dataLeft_ = 0;
    bool sawFormat_ = false;
public:
    Status begin(uint32_t rate) {
        input_.reset();
        sawFormat_ = false;
        uint8_t header[12];
        auto read = input_.take(header, 12);
        if (read.isErr()) return read;
        if (!tag(header, "RIFF") || !tag(header + 8, "WAVE") || le32(header + 4) < 4)
            return Status::err(SC_INVALID);
        riffLeft_ = le32(header + 4) - 4;
        return chunks(rate, false);
    }
    Result<uint32_t> read(int16_t* samples, uint32_t capacity, uint32_t rate) {
        if (!capacity || !samples) return Result<uint32_t>::err(SC_INVALID);
        auto n = dataLeft_ / 2;
        if (n > capacity) n = capacity;
        if (n) {
            auto read = input_.take(reinterpret_cast<uint8_t*>(samples), n * 2);
            if (read.isErr()) return Result<uint32_t>::err(read.error());
            dataLeft_ -= n * 2;
            return Result<uint32_t>::ok(n);
        }
        auto status = chunks(rate, true);
        return status.map([](Unit) { return uint32_t(0); });
    }
private:
    Status chunks(uint32_t rate, bool afterData) {
        uint8_t header[16];
        while (riffLeft_) {
            if (riffLeft_ < 8) return Status::err(SC_INVALID);
            auto status = input_.take(header, 8);
            if (status.isErr()) return status;
            riffLeft_ -= 8;
            const auto size = le32(header + 4), pad = size & 1;
            if (size > riffLeft_ || pad > riffLeft_ - size) return Status::err(SC_INVALID);
            riffLeft_ -= size + pad;
            if (tag(header, "fmt ")) {
                if (sawFormat_ || size < 16) return Status::err(SC_INVALID);
                status = input_.take(header, 16);
                if (status.isErr()) return status;
                if (le16(header) != 1 || le16(header + 2) != 1 || le32(header + 4) != rate ||
                    le32(header + 8) != rate * 2 || le16(header + 12) != 2 || le16(header + 14) != 16)
                    return Status::err(SC_UNAVAILABLE);
                sawFormat_ = true;
                status = input_.take(nullptr, size - 16 + pad);
            } else if (tag(header, "data")) {
                if (!sawFormat_ || afterData || !size || pad) return Status::err(SC_INVALID);
                dataLeft_ = size;
                return Status::ok({});
            } else {
                status = input_.take(nullptr, size + pad);
            }
            if (status.isErr()) return status;
        }
        if (!afterData) return Status::err(SC_INVALID);
        auto tail = input_.available();
        if (tail.isErr()) return Status::err(tail.error());
        return tail.value() == 0 ? Status::ok({}) : Status::err(SC_INVALID);
    }
};
inline voice::Failure failure(sc_status code) {
    using Code = voice::Failure::Code;
    switch (code) {
    case SC_BUSY: return {Code::deviceBusy, "VOICEVOX stream is busy"};
    case SC_LIMIT: return {Code::resourceExhausted, "VOICEVOX buffer limit"};
    case SC_UNAVAILABLE: return {Code::unsupportedCapability, "unsupported VOICEVOX format"};
    default: return {Code::providerFailed, "VOICEVOX request or WAV failed"};
    }
}
}

class VoicevoxTTS final : public voice::TTS, private voice::Synthesis, private voice::AudioSource {
    Text base_;
    uint32_t defaultSpeaker_, speakerId_{};
    voice::Scope scope_{};
    bool active_{}, sealed_{}, response_{};
    sc_status failed_ = SC_OK;
    Http http_{};
    Http::Request<18432> request_{};
    uint8_t query_[16384]{};
    detail::Buffer<1024> text_{};
    detail::WaveReader wave_{};

    static bool defaultVoice(Text voice) {
        if (voice.size != 7) return false;
        for (uint32_t i = 0; i < 7; ++i) if (voice.data[i] != "default"[i]) return false;
        return true;
    }
    voice::Failure cancelled() const { return {voice::Failure::Code::cancelled, "VOICEVOX session is closed"}; }
    voice::ProviderStatus fail(sc_status code) {
        if (response_) http_.close();
        response_ = false;
        failed_ = code;
        return voice::ProviderStatus::err(detail::failure(code));
    }

    Status beginRequest() {
        detail::Buffer<2048> url;
        if (!url.append(base_) || !url.append("/audio_query?text=") || !url.escaped(text_.view()) ||
            !url.append("&speaker=") || !url.speaker(speakerId_)) return Status::err(SC_LIMIT);
        auto opened = http_.open(request_, Http::Method::post, url.view(), "application/x-www-form-urlencoded");
        if (opened.isErr()) return Status::err(opened.error());
        sc_status code = opened.value() == 200 ? SC_OK : SC_IO;
        uint32_t querySize = 0;
        Http::Chunk<1024> chunk;
        while (code == SC_OK) {
            auto read = http_.read(chunk);
            if (read.isErr()) { code = read.error(); break; }
            auto bytes = read.value();
            if (!bytes.size) break;
            if (bytes.size > sizeof(query_) - querySize) { code = SC_LIMIT; break; }
            detail::copy(query_ + querySize, bytes.data, bytes.size);
            querySize += bytes.size;
        }
        auto closed = http_.close();
        if (code != SC_OK) return Status::err(code);
        if (closed.isErr()) return closed;
        if (!querySize) return Status::err(SC_INVALID);
        url.used = 0;
        if (!url.append(base_) || !url.append("/synthesis?speaker=") || !url.speaker(speakerId_))
            return Status::err(SC_LIMIT);
        opened = http_.open(request_, Http::Method::post, url.view(), "application/json", {}, {query_, querySize});
        if (opened.isErr()) return Status::err(opened.error());
        response_ = true;
        return opened.value() == 200 ? wave_.begin(format().sampleRate) : Status::err(SC_IO);
    }

    voice::AudioSource& output() override { return *this; }
    voice::PcmFormat format() const override { return {24000, 1}; }
    voice::ProviderStatus write(Text text) override {
        if (!active_ || sealed_ || scope_.cancelled()) return voice::ProviderStatus::err(cancelled());
        if (failed_ != SC_OK) return voice::ProviderStatus::err(detail::failure(failed_));
        if (response_) return voice::ProviderStatus::err(detail::failure(SC_BUSY));
        return text_.append(text) ? voice::ProviderStatus::ok({}) : voice::ProviderStatus::err(detail::failure(SC_LIMIT));
    }
    voice::ProviderStatus flush() override {
        if (!active_ || sealed_ || scope_.cancelled()) return voice::ProviderStatus::err(cancelled());
        if (failed_ != SC_OK) return voice::ProviderStatus::err(detail::failure(failed_));
        if (response_) return voice::ProviderStatus::err(detail::failure(SC_BUSY));
        if (!text_.used) return voice::ProviderStatus::ok({});
        auto result = beginRequest();
        text_.used = 0;
        return result.isOk() ? voice::ProviderStatus::ok({}) : fail(result.error());
    }
    voice::ProviderStatus endInput() override {
        if (!active_ || scope_.cancelled()) return voice::ProviderStatus::err(cancelled());
        if (failed_ != SC_OK) return voice::ProviderStatus::err(detail::failure(failed_));
        if (!sealed_ && text_.used) {
            auto result = flush();
            if (result.isErr()) return result;
        }
        sealed_ = true;
        return voice::ProviderStatus::ok({});
    }
    voice::ProviderResult<uint32_t> read(int16_t* samples, uint32_t capacity) override {
        using Read = voice::ProviderResult<uint32_t>;
        if (!active_ || scope_.cancelled()) return Read::err(cancelled());
        if (failed_ != SC_OK) return Read::err(detail::failure(failed_));
        if (!response_) return Read::ok(0);
        auto n = wave_.read(samples, capacity, format().sampleRate);
        if (n.isErr()) return Read::err(fail(n.error()).error());
        if (!n.value()) {
            auto closed = http_.close();
            response_ = false;
            if (closed.isErr()) return Read::err(fail(closed.error()).error());
        }
        return Read::ok(n.value());
    }
    void close() override {
        if (response_) http_.close();
        active_ = response_ = sealed_ = false;
        failed_ = SC_OK;
        text_.used = 0;
    }
public:
    constexpr VoicevoxTTS(Text base, uint32_t speaker = 1) : base_(base), defaultSpeaker_(speaker) {}
    Capabilities capabilities() const override { return {Capabilities::Input::segmented, Capabilities::Output::streaming}; }
    voice::ProviderResult<voice::Synthesis*> open(const Options& options) override {
        using Open = voice::ProviderResult<voice::Synthesis*>;
        if (active_) return Open::err(detail::failure(SC_BUSY));
        if (options.scope.cancelled()) return Open::err(cancelled());
        if (options.format.sampleRate != 24000 || options.format.channels != 1) return Open::err(detail::failure(SC_UNAVAILABLE));
        speakerId_ = defaultSpeaker_;
        if (options.voice.size && !(defaultVoice(options.voice))) {
            speakerId_ = 0;
            for (uint32_t i = 0; i < options.voice.size; ++i) {
                uint32_t d = uint8_t(options.voice.data[i]) - uint32_t('0');
                if (d > 9 || speakerId_ > (UINT32_MAX - d) / 10) return Open::err(detail::failure(SC_UNAVAILABLE));
                speakerId_ = speakerId_ * 10 + d;
            }
        }
        scope_ = options.scope;
        active_ = true;
        return Open::ok(this);
    }
};
}
