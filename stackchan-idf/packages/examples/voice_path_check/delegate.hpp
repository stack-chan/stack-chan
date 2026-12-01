#pragma once
#include "stackchan/live.hpp"
#include "stackchan/responses_model.hpp"
#ifdef STACKCHAN_PATH_CHAT
#include "chat_text.hpp"
#endif

namespace voice_path {
using namespace stackchan;
using namespace stackchan::voice;
inline Status delegate(Text modelName, Text modelUrl, Text modelKey) {
    static sc_live_delegation_context input{};
#ifdef STACKCHAN_PATH_CHAT
    input.format = SC_LIVE_CHAT_MESSAGES;
#else
    input.format = SC_LIVE_RESPONSES_INPUT;
#endif
    static sc_live_delegation_reply reply{};
    auto available = live::nextDelegation(input);
    if (available.isErr() || !input.job)
        return available;
    if (input.bytes > sizeof(input.json))
        return Status::err(SC_INVALID);
#ifdef STACKCHAN_PATH_CHAT
    static ChatText model(modelName, modelUrl, modelKey);
#else
    static ResponsesModel::Workspace workspace;
    static ResponsesModel model(modelKey, modelName, workspace, modelUrl, true);
#endif
    InputItem item{ProviderItem{{}, model.identity(), {input.json, input.bytes}, true}};
    auto result = model.createResponse({"Reply in one short sentence. This is an audio path test.",
                                        {&item, input.bytes ? 1U : 0U},
                                        {},
                                        ResponseRequest::ToolChoice::automatic,
                                        0},
                                       {});
    reply.job = input.job;
    reply.bytes = 0;
    if (result.isOk() && result.value().status == ModelResponse::Status::completed) {
        auto output = result.value().output;
        for (unsigned i = 0; i < output.size; ++i) {
            const auto& item = output.data[i];
            if (item.type == OutputItem::Type::functionCall) {
                reply.bytes = 0;
                return live::finishDelegation(reply);
            }
            if (item.type != OutputItem::Type::message || item.message.phase == Phase::commentary)
                continue;
            for (unsigned j = 0; j < item.message.content.size; ++j) {
                auto part = item.message.content.data[j].text;
                if (part.size > sizeof(reply.text) - reply.bytes) {
                    reply.bytes = 0;
                    return live::finishDelegation(reply);
                }
                detail::copy(reply.text + reply.bytes, part.data, part.size);
                reply.bytes += part.size;
            }
        }
    }
    return live::finishDelegation(reply);
}
} // namespace voice_path
