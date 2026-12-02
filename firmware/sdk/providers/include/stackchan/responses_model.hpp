#pragma once
#include "responses_input.hpp"
#include "stackchan/responses_abi.h"

namespace stackchan::voice {
struct ResponsesPlacement {
    void* address;
};
} // namespace stackchan::voice
inline void* operator new(size_t, stackchan::voice::ResponsesPlacement where) noexcept {
    return where.address;
}
namespace stackchan::voice {
class ResponsesModel final : public LLM {
    Text key_, model_;
    Text endpoint;
    web::Buffer<160> provider_;
    struct Encoding {
        responses::ModelWriter<65536> body;
        Http::Request<67840> packet;
    };
    struct Decoding {
        struct {
            uint32_t size;
            char data[SC_TEXT_EVENT_BYTES];
        } packet;
        OutputItem items[32];
        OutputContent parts[64];
        ModelResponse::Usage usage;
    };

  public:
    union Workspace {
        Encoding send;
        Decoding read;
        Workspace() {}
    };

  private:
    Workspace& ws_;
    bool compactText_{};
    using Reply = ProviderResult<ModelResponse>;
    static Reply failed(Text reason) { return Reply::err({Failure::Code::providerFailed, reason}); }
    struct Reader {
        const char* data;
        uint32_t size;
        bool valid = true;
        uint32_t word() {
            if (size < 4) {
                valid = false;
                return 0;
            }
            uint32_t value{};
            detail::copy(&value, data, 4);
            data += 4;
            size -= 4;
            return value;
        }
        Text text() {
            auto n = word();
            if (n > size) {
                valid = false;
                return {};
            }
            Text s{data, n};
            data += n;
            size -= n;
            return s;
        }
    };
    Reply unpack(Decoding& d, uint32_t n) {
        Reader r{d.packet.data, n};
        const auto complete = r.word(), metered = r.word();
        d.usage = {r.word(), r.word()};
        auto id = r.text();
        const auto count = r.word();
        if (count > 32)
            return failed("Response item limit");
        unsigned parts = 0;
        for (unsigned i = 0; i < count; ++i) {
            auto kind = r.word();
            auto itemId = r.text();
            if (kind == 1)
                d.items[i] = FunctionCall{itemId, r.text(), r.text(), r.text()};
            else if (kind == 2)
                d.items[i] = ProviderItem{itemId, provider_.text(), r.text()};
            else if (kind == 0) {
                auto phase = r.word(), amount = r.word(), start = parts;
                if (phase > 2 || amount > 64 - parts)
                    return failed("Invalid message parts");
                for (unsigned j = 0; j < amount; ++j) {
                    auto type = r.word();
                    if (type > 1)
                        return failed("Invalid message content");
                    d.parts[parts++] = {static_cast<OutputContent::Type>(type), r.text()};
                }
                d.items[i] = OutputMessage{itemId, static_cast<Phase>(phase), {d.parts + start, amount}};
            } else
                return failed("Invalid response item");
        }
        if (!r.valid || r.size)
            return failed("Invalid response fields");
        return Reply::ok({id,
                          complete ? ModelResponse::Status::completed : ModelResponse::Status::incomplete,
                          {d.items, count},
                          metered ? &d.usage : nullptr});
    }

  public:
    ResponsesModel(Text key, Text model, Workspace& workspace,
                   Text url = "https://api.openai.com/v1/responses", bool compactText = false)
        : key_(key), model_(model), endpoint(url), ws_(workspace), compactText_(compactText) {
        provider_.append(endpoint);
        provider_.byte('#');
        provider_.append(model);
    }
    Capabilities capabilities() const override { return {true, true}; }
    Text identity() const { return provider_.text(); }
    Reply createResponse(const ResponseRequest& req, const AgentOptions& opts) override {
        constexpr Failure cancelled{Failure::Code::cancelled, "Response cancelled"};
        if (opts.scope.cancelled())
            return Reply::err(cancelled);
        if (!provider_.good() || !apiKeyValid(key_))
            return failed("Invalid model configuration");
        auto* s = new (ResponsesPlacement{&ws_.send}) Encoding;
        if (!responses::prepare(s->body, req, model_, provider_.text(), compactText_))
            return Reply::err({Failure::Code::resourceExhausted, "Unsupported or oversized request"});
        auto body = s->body.finish();
        if (!body.size)
            return failed("Invalid model request");
        auto status = openAiPost(s->packet, endpoint, key_, "application/json",
                                 {reinterpret_cast<const uint8_t*>(body.data), body.size});
        if (status.isErr())
            return failed("Responses request failed");
        auto& d = *new (ResponsesPlacement{&ws_.read}) Decoding;
        int32_t n = status.value() == 200
                        ? stackchan_call(SC_TEXT_RECEIVE, d.packet.data, sizeof(d.packet.data))
                        : SC_IO;
        Http{}.close();
        if (opts.scope.cancelled())
            return Reply::err(cancelled);
        if (n <= 0 || uint32_t(n) > sizeof(d.packet.data))
            return failed("Responses stream failed");
        d.packet.size = uint32_t(n);
        n = stackchan_call(SC_MODEL_DECODE, &d.packet, sizeof(d.packet));
        if (n <= 0 || uint32_t(n) > sizeof(d.packet.data))
            return failed("Invalid response output");
        return unpack(d, uint32_t(n));
    }
};
} // namespace stackchan::voice
