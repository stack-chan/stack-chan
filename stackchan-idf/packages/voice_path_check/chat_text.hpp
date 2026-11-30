#pragma once
#include "stackchan/json_view.hpp"
#include "stackchan/openai_http.hpp"
#include "stackchan/responses_abi.h"

namespace voice_path {
using namespace stackchan;
using namespace stackchan::voice;
class ChatText final : public LLM {
    Text model_, endpoint_, key_;
    web::Buffer<65536> body_{web::ReserveBuffer{}};
    web::Buffer<16384> delta_{web::ReserveBuffer{}};
    Http::Request<68096> packet_;
    sc_chat_reply reply_{};
    OutputContent content_{};
    OutputItem result_{OutputMessage{}};

    bool request(const ResponseRequest& req) {
        body_.clear();
        body_.append("{\"model\":");
        body_.quote(model_);
        body_.append(",\"stream\":true,\"max_tokens\":1024,\"messages\":[{\"role\":\"system\",\"content\":");
        body_.quote(req.instructions);
        body_.byte('}');
        for (uint32_t i = 0; i < req.input.size; ++i) {
            const auto& m = req.input.data[i];
            if (m.type == InputItem::Type::providerItem && m.provider.sequence &&
                m.provider.provider.data == endpoint_.data && m.provider.provider.size == endpoint_.size) {
                body_.byte(',');
                body_.append(m.provider.valueJson);
            } else if (m.type == InputItem::Type::inputMessage) {
                body_.append(",{\"role\":");
                body_.quote(m.input.role == Role::user ? Text("user") : Text("system"));
                body_.append(",\"content\":[");
                for (uint32_t j = 0; j < m.input.content.size; ++j) {
                    const auto& part = m.input.content.data[j];
                    if (part.type != InputContent::Type::text)
                        return false;
                    if (j)
                        body_.byte(',');
                    body_.append("{\"type\":\"text\",\"text\":");
                    body_.quote(part.text);
                    body_.byte('}');
                }
                body_.append("]}");
            } else if (m.type == InputItem::Type::outputMessage) {
                delta_.clear();
                for (uint32_t j = 0; j < m.output.content.size; ++j)
                    delta_.append(m.output.content.data[j].text);
                if (!delta_.good())
                    return false;
                body_.append(",{\"role\":\"assistant\",\"content\":");
                body_.quote(delta_.text());
                body_.byte('}');
            } else
                return false;
        }
        body_.append("]}");
        return body_.good();
    }

  public:
    ChatText(Text model, Text endpoint, Text key) : model_(model), endpoint_(endpoint), key_(key) {}
    Text identity() const { return endpoint_; }
    Capabilities capabilities() const override { return {false, false}; }
    ProviderResult<ModelResponse> createResponse(const ResponseRequest& req,
                                                 const AgentOptions& opts) override {
        using Reply = ProviderResult<ModelResponse>;
        if (!request(req))
            return Reply::err({Failure::Code::resourceExhausted, "Invalid text request"});
        auto body = body_.text();
        auto status = openAiPost(packet_, endpoint_, key_, "application/json",
                                 {reinterpret_cast<const uint8_t*>(body.data), body.size},
                                 Http::Timeout::total45Seconds);
        if (status.isErr())
            return Reply::err({Failure::Code::providerFailed, "Chat request failed"});
        const bool ok = status.value() == 200 && !opts.scope.cancelled() &&
                        detail::call(SC_CHAT_RECEIVE, &reply_, sizeof(reply_)).isOk();
        Http{}.close();
        if (!ok || opts.scope.cancelled() || reply_.text_bytes > sizeof(reply_.text) ||
            reply_.id_bytes > sizeof(reply_.id))
            return Reply::err({Failure::Code::providerFailed, "Incomplete Chat stream"});
        Text id{reply_.id, reply_.id_bytes};
        content_ = {OutputContent::Type::outputText, {reply_.text, reply_.text_bytes}};
        result_ = OutputMessage{id, Phase::finalAnswer, {&content_, 1}};
        return Reply::ok({id, ModelResponse::Status::completed, {&result_, 1}, nullptr});
    }
};
} // namespace voice_path
