#pragma once
#include "stackchan/cascaded_conversation.hpp"

namespace dialogue {
using namespace stackchan;
using namespace stackchan::voice;

template <uint32_t N> struct Buffer {
    char data[N]{};
    uint32_t used{};
    Text view() const { return {data, used}; }
    void clear() { used = 0; }
    bool append(Text text) {
        if (text.size > N - used)
            return false;
        detail::copy(data + used, text.data, text.size);
        used += text.size;
        return true;
    }
    bool assign(Text text) {
        clear();
        return append(text);
    }
};

struct Transport {
    static constexpr uint32_t bodyLimit = 60000;
    Http::Request<bodyLimit + 512> request{};
    Http::Chunk<2048> chunk{};
    template <uint32_t N> Status post(Text url, Text type, Bytes body, Buffer<N> &output) {
        Http http;
        output.clear();
        auto opened = http.open(request, Http::Method::post, url, type, {}, body);
        if (opened.isErr())
            return Status::err(opened.error());
        auto status = opened.value() >= 200 && opened.value() < 300 ? SC_OK : SC_IO;
        if (opened.value() != 204) {
            while (status == SC_OK) {
                auto read = http.read(chunk);
                if (read.isErr()) {
                    status = read.error();
                    break;
                }
                auto bytes = read.value();
                if (!bytes.size)
                    break;
                if (!output.append({reinterpret_cast<const char *>(bytes.data), bytes.size})) {
                    status = SC_LIMIT;
                    break;
                }
            }
        }
        const auto closed = http.close();
        return status == SC_OK ? closed : Status::err(status);
    }
};

class LanStt final : public STT, private Transcription, private AudioSink {
    Transport &transport_;
    int16_t (&samples_)[16000 * 8];
    uint32_t count_{}, uploaded_{};
    bool active_{}, prepared_{}, serverHasParts_{}, responseOpen_{}, responseComplete_{};
    Options options_{};
    Buffer<1536> result_{};
    static constexpr Failure io{Failure::Code::providerFailed, "STT transport"};
    PcmFormat format() const override { return {16000, 1}; }
    AudioSink &input() override { return *this; }
    ProviderStatus write(View<int16_t> part) override {
        if (!active_ || options_.scope.cancelled())
            return ProviderStatus::err(io);
        if (part.size > sizeof(samples_) / 2 - count_)
            return ProviderStatus::err({Failure::Code::resourceExhausted, "Recording full"});
        detail::copy(samples_ + count_, part.data, part.size * 2);
        count_ += part.size;
        return ProviderStatus::ok({});
    }
    Status send(Text url, uint32_t n) {
        auto data = reinterpret_cast<const uint8_t *>(samples_) + uploaded_;
        auto sent = transport_.post(url, "application/octet-stream", {data, n}, result_);
        if (sent.isOk())
            uploaded_ += n;
        return sent;
    }
    ProviderStatus finish() override {
        if (!active_ || !responseComplete_ || !result_.used)
            return ProviderStatus::err(io);
        serverHasParts_ = false;
        uint32_t i = 0;
        while (i < result_.used) {
            const auto *p = reinterpret_cast<const uint8_t *>(result_.data + i);
            if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
                ++i;
            else if (result_.used - i >= 3 && p[0] == 0xe3 && p[1] == 0x80 && p[2] == 0x80)
                i += 3;
            else
                break;
        }
        if (i == result_.used)
            return ProviderStatus::err(io);
        options_.onTranscript({options_.utteranceId, result_.view(), true});
        return ProviderStatus::ok({});
    }
    void close() override {
        if (responseOpen_)
            Http{}.close();
        responseOpen_ = responseComplete_ = active_ = false;
    }

  public:
    constexpr LanStt(Transport &transport, int16_t (&samples)[16000 * 8])
        : transport_(transport), samples_(samples) {}
    ProviderResult<Transcription *> open(const Options &options) override {
        if (active_ || options.format.sampleRate != 16000 || options.format.channels != 1)
            return ProviderResult<Transcription *>::err(io);
        options_ = options;
        active_ = true;
        count_ = uploaded_ = 0;
        prepared_ = false;
        return ProviderResult<Transcription *>::ok(this);
    }
    uint32_t captured() const { return count_; }
    Status startRequest() {
        const uint32_t n = count_ * 2 - uploaded_;
        if (!active_ || responseOpen_ || n > Transport::bodyLimit)
            return Status::err(SC_INVALID);
        auto data = reinterpret_cast<const uint8_t *>(samples_) + uploaded_;
        result_.clear();
        auto opened = Http{}.open(transport_.request, Http::Method::post, STACKCHAN_PCM_ORIGIN "/transcribe",
                                  "application/octet-stream", {}, {data, n});
        if (opened.isErr())
            return Status::err(opened.error());
        responseOpen_ = true;
        return opened.value() == 200 ? Status::ok({}) : Status::err(SC_IO);
    }
    Result<bool> pollResponse() {
        if (!responseOpen_)
            return Result<bool>::err(SC_BUSY);
        auto read = Http{}.read(transport_.chunk);
        if (read.isErr())
            return Result<bool>::err(read.error());
        auto bytes = read.value();
        if (bytes.size) {
            if (!result_.append({reinterpret_cast<const char *>(bytes.data), bytes.size}))
                return Result<bool>::err(SC_LIMIT);
            return Result<bool>::ok(false);
        }
        auto closed = Http{}.close();
        responseOpen_ = false;
        responseComplete_ = closed.isOk();
        return closed.isOk() ? Result<bool>::ok(true) : Result<bool>::err(closed.error());
    }
    Result<bool> prepareFinal() {
        if (!prepared_ && (count_ * 2 > Transport::bodyLimit || serverHasParts_)) {
            auto reset = transport_.post(STACKCHAN_PCM_ORIGIN "/transcribe-reset", "application/octet-stream",
                                         {}, result_);
            if (reset.isErr())
                return Result<bool>::err(reset.error());
            prepared_ = true;
            serverHasParts_ = false;
            return Result<bool>::ok(false);
        }
        if (count_ * 2 - uploaded_ <= Transport::bodyLimit)
            return Result<bool>::ok(true);
        serverHasParts_ = true;
        auto status = send(STACKCHAN_PCM_ORIGIN "/transcribe-part", Transport::bodyLimit);
        return status.isErr() ? Result<bool>::err(status.error()) : Result<bool>::ok(false);
    }
};
class LanAgent final : public Agent {
    Transport &transport_;
    Buffer<15000> messages_{};
    Buffer<1536> answer_{};
    OutputContent content_{};
    OutputItem output_{OutputMessage{}};
    bool message(bool assistant, Text text) {
        const uint32_t header[]{assistant ? 1u : 0u, text.size};
        return messages_.append({reinterpret_cast<const char *>(header), sizeof(header)}) &&
               messages_.append(text);
    }

  public:
    constexpr explicit LanAgent(Transport &transport) : transport_(transport) {}
    Status encode(const AgentRequest &req) {
        messages_.clear();
        answer_.clear();
        for (uint32_t i = 0; i < req.input.size; ++i) {
            const auto &item = req.input.data[i];
            const bool assistant = item.type == InputItem::Type::outputMessage;
            if (!assistant && item.type != InputItem::Type::inputMessage)
                return Status::err(SC_INVALID);
            Text text;
            if (assistant && item.output.content.size)
                text = item.output.content.data[0].text;
            if (!assistant && item.input.content.size)
                text = item.input.content.data[0].text;
            if (!text.size || !message(assistant, text))
                return Status::err(SC_LIMIT);
        }
        return Status::ok({});
    }
    bool responseOpen{};
    Status startRequest() {
        Bytes body{reinterpret_cast<const uint8_t *>(messages_.data), messages_.used};
        auto opened = Http{}.open(transport_.request, Http::Method::post, STACKCHAN_PCM_ORIGIN "/respond",
                                  "application/octet-stream", {}, body);
        if (opened.isErr())
            return Status::err(opened.error());
        responseOpen = true;
        return opened.value() == 200 ? Status::ok({}) : Status::err(SC_IO);
    }
    void closeResponse() {
        if (responseOpen) {
            Http{}.close();
            responseOpen = false;
        }
    }
    Result<bool> pollResponse() {
        if (!responseOpen)
            return Result<bool>::err(SC_BUSY);
        auto read = Http{}.read(transport_.chunk);
        if (read.isErr())
            return Result<bool>::err(read.error());
        auto bytes = read.value();
        if (!bytes.size) {
            closeResponse();
            return Result<bool>::ok(true);
        }
        return answer_.append({reinterpret_cast<const char *>(bytes.data), bytes.size})
                   ? Result<bool>::ok(false)
                   : Result<bool>::err(SC_LIMIT);
    }
    AgentResult run(const AgentRequest &, const AgentOptions &options) override {
        if (options.scope.cancelled() || responseOpen || !answer_.used)
            return AgentResult(Failure{Failure::Code::providerFailed, "LLM response incomplete"}, {});
        content_ = {OutputContent::Type::outputText, answer_.view()};
        output_ = OutputItem(OutputMessage{{}, Phase::finalAnswer, {&content_, 1}});
        return AgentResult(ModelResponse{{}, ModelResponse::Status::completed, {&output_, 1}, nullptr}, {});
    }
};
} // namespace dialogue
