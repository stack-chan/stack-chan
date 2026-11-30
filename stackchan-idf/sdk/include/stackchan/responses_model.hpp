#pragma once
#include "responses_abi.h"
#include "responses_input.hpp"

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
    static constexpr Text endpoint = "https://api.openai.com/v1/responses";
    web::Buffer<160> provider_;
    struct Encoding {
        web::Buffer<65536> body;
        Http::Request<67840> packet;
    };
    struct Decoding {
        char terminal[SC_TEXT_EVENT_BYTES];
        web::Buffer<SC_TEXT_EVENT_BYTES> field, strings;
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
    unsigned count_{}, parts_{};
    bool valid_{};
    using Reply = ProviderResult<ModelResponse>;
    static Reply failed(Text reason) { return Reply::err({Failure::Code::providerFailed, reason}); }
    Text field(JsonView view) {
        auto& d = ws_.read;
        if (!valid_ || !view.valid() || !d.field.decode({view.data(), uint32_t(view.size())})) {
            valid_ = false;
            return {};
        }
        auto old = d.strings.text().size;
        d.strings.append(d.field.text());
        valid_ = d.strings.good();
        return valid_ ? Text{d.strings.text().data + old, d.field.text().size} : Text{};
    }
    bool item(JsonView value) {
        if (count_ == 32)
            return false;
        auto& d = ws_.read;
        auto type = value.field("type");
        auto id = field(value.field("id"));
        if (!valid_ || !type.valid() || !type.size() || *type.data() != '"')
            return false;
        if (type.equals("\"function_call\"")) {
            d.items[count_++] = FunctionCall{id, field(value.field("call_id")), field(value.field("name")),
                                             field(value.field("arguments"))};
        } else if (type.equals("\"message\"")) {
            if (!value.field("role").equals("\"assistant\""))
                return false;
            auto phase = value.field("phase");
            Phase p = phase.equals("\"commentary\"")     ? Phase::commentary
                      : phase.equals("\"final_answer\"") ? Phase::finalAnswer
                                                         : Phase::unspecified;
            unsigned start = parts_;
            bool ok = value.field("content").elements([&](JsonView part) {
                if (parts_ == 64)
                    return false;
                auto kind = part.field("type");
                if (kind.equals("\"output_text\""))
                    d.parts[parts_++] = {OutputContent::Type::outputText, field(part.field("text"))};
                else if (kind.equals("\"refusal\""))
                    d.parts[parts_++] = {OutputContent::Type::refusal, field(part.field("refusal"))};
                else
                    return false;
                return valid_;
            });
            if (!ok)
                return false;
            d.items[count_++] = OutputMessage{id, p, {d.parts + start, parts_ - start}};
        } else {
            d.items[count_++] = ProviderItem{id, provider_.text(), {value.data(), uint32_t(value.size())}};
        }
        return valid_;
    }

  public:
    ResponsesModel(Text key, Text model, Workspace& workspace) : key_(key), model_(model), ws_(workspace) {
        provider_.append(endpoint);
        provider_.byte('#');
        provider_.append(model);
    }
    Capabilities capabilities() const override { return {true, true}; }
    Reply createResponse(const ResponseRequest& req, const AgentOptions& opts) override {
        constexpr Failure cancelled{Failure::Code::cancelled, "Response cancelled"};
        if (opts.scope.cancelled())
            return Reply::err(cancelled);
        if (!provider_.good() || !apiKeyValid(key_))
            return failed("Invalid model configuration");
        auto* s = new (ResponsesPlacement{&ws_.send}) Encoding;
        if (!responses::prepare(s->body, req, model_, provider_.text()))
            return Reply::err({Failure::Code::resourceExhausted, "Unsupported or oversized request"});
        auto body = s->body.text();
        auto status = openAiPost(s->packet, endpoint, key_, "application/json",
                                 {reinterpret_cast<const uint8_t*>(body.data), body.size});
        if (status.isErr())
            return failed("Responses request failed");
        auto& d = *new (ResponsesPlacement{&ws_.read}) Decoding;
        int32_t n =
            status.value() == 200 ? stackchan_call(SC_TEXT_RECEIVE, d.terminal, sizeof(d.terminal)) : SC_IO;
        Http{}.close();
        if (opts.scope.cancelled())
            return Reply::err(cancelled);
        if (n <= 0 || uint32_t(n) > sizeof(d.terminal))
            return failed("Responses stream failed");
        count_ = parts_ = 0;
        valid_ = true;
        auto response = JsonView::parse(d.terminal, n).field("response");
        auto id = field(response.field("id"));
        auto state = response.field("status");
        bool complete = state.equals("\"completed\"");
        if (!valid_ || (!complete && !state.equals("\"incomplete\"")) ||
            !response.field("output").elements([&](JsonView value) { return item(value); }))
            return failed("Invalid response output");
        auto usage = response.field("usage");
        int input{}, output{};
        const bool metered = usage.field("input_tokens").integer(input) &&
                             usage.field("output_tokens").integer(output) && input >= 0 && output >= 0;
        d.usage = {unsigned(input), unsigned(output)};
        return Reply::ok({id,
                          complete ? ModelResponse::Status::completed : ModelResponse::Status::incomplete,
                          {d.items, count_},
                          metered ? &d.usage : nullptr});
    }
};
} // namespace stackchan::voice
