#pragma once
#include "voice_contracts.hpp"

namespace stackchan::voice {
template <unsigned MaxItems = 64, unsigned MaxParts = 64, unsigned TextBytes = 24576>
class ToolAgent final : public Agent {
    LLM& model_;
    ToolSet& tools_;
    Text instructions_;
    unsigned rounds_;
    InputItem items_[MaxItems]{};
    OutputContent parts_[MaxParts]{};
    char bytes_[TextBytes]{};
    unsigned count_{}, first_{}, partsUsed_{}, bytesUsed_{};
    bool overflow_{};

    Text keep(Text src) {
        if (src.size > TextBytes - bytesUsed_) {
            overflow_ = true;
            return {};
        }
        char* start = bytes_ + bytesUsed_;
        detail::copy(start, src.data, src.size);
        bytesUsed_ += src.size;
        return {start, src.size};
    }
    void add(InputItem item) {
        if (count_ == MaxItems)
            overflow_ = true;
        else
            items_[count_++] = item;
    }
    void append(const OutputItem& item) {
        switch (item.type) {
        case OutputItem::Type::message: {
            const auto& m = item.message;
            if (m.content.size > MaxParts - partsUsed_) {
                overflow_ = true;
                return;
            }
            auto* start = parts_ + partsUsed_;
            for (uint32_t i = 0; i < m.content.size; ++i) {
                auto part = m.content.data[i];
                parts_[partsUsed_++] = {part.type, keep(part.text)};
            }
            add(OutputMessage{keep(m.id), m.phase, {start, m.content.size}});
            break;
        }
        case OutputItem::Type::functionCall: {
            const auto& c = item.call;
            add(FunctionCall{keep(c.id), keep(c.callId), keep(c.name), keep(c.arguments)});
            break;
        }
        case OutputItem::Type::providerItem: {
            const auto& p = item.provider;
            add(ProviderItem{keep(p.id), keep(p.provider), keep(p.valueJson)});
            break;
        }
        }
    }
    View<InputItem> added() const { return {items_ + first_, count_ - first_}; }
    static bool equal(Text l, Text r) {
        return l.size == r.size && (!l.size || !__builtin_memcmp(l.data, r.data, l.size));
    }

  public:
    ToolAgent(LLM& model, ToolSet& tools, Text instructions, unsigned maxToolRounds)
        : model_(model), tools_(tools), instructions_(instructions), rounds_(maxToolRounds) {}
    AgentResult run(const AgentRequest& request, const AgentOptions& opts) override {
        constexpr Failure limit{Failure::Code::resourceExhausted, "Agent context limit"};
        constexpr Failure cancelled{Failure::Code::cancelled, "Agent cancelled"};
        count_ = first_ = bytesUsed_ = partsUsed_ = 0;
        overflow_ = false;
        if (request.input.size > MaxItems)
            return {limit, {}};
        for (unsigned i = 0; i < request.input.size; ++i)
            add(request.input.data[i]);
        first_ = count_;
        auto definitions = tools_.definitions();
        if (definitions.size && !model_.capabilities().tools)
            return {{Failure::Code::unsupportedCapability, "Model does not accept tools"}, {}};
        for (unsigned round = 0;; ++round) {
            if (opts.scope.cancelled())
                return {cancelled, added()};
            auto choice = definitions.size && round == rounds_ ? ResponseRequest::ToolChoice::none
                                                               : ResponseRequest::ToolChoice::automatic;
            auto result = model_.createResponse({instructions_, {items_, count_}, definitions, choice}, opts);
            if (opts.scope.cancelled())
                return {cancelled, added()};
            if (result.isErr())
                return {result.error(), added()};
            const auto& response = result.value();
            const bool incomplete = response.status == ModelResponse::Status::incomplete;
            const unsigned start = count_;
            for (unsigned i = 0; i < response.output.size; ++i) {
                const auto& item = response.output.data[i];
                if (!incomplete || item.type == OutputItem::Type::message)
                    append(item);
                if (overflow_)
                    return {limit, {}};
            }
            bool hadCall = false, failed = false;
            Failure failure{};
            const unsigned end = count_;
            for (unsigned i = start; i < end; ++i) {
                if (items_[i].type != InputItem::Type::functionCall)
                    continue;
                hadCall = true;
                const auto& call = items_[i].call;
                Text output = R"({"status":"not_executed"})";
                if (!failed && round >= rounds_) {
                    failed = true;
                    failure = {Failure::Code::resourceExhausted, "Tool round limit"};
                }
                if (!failed && opts.scope.cancelled()) {
                    failed = true;
                    failure = cancelled;
                }
                if (!failed) {
                    auto tool = tools_.execute(
                        call, {opts.scope, request.sessionId, request.turnId, call.callId, {}});
                    if (tool.isOk() && equal(call.callId, tool.value().callId))
                        output = keep(tool.value().output);
                    else {
                        failed = true;
                        failure = tool.isErr()
                                      ? tool.error()
                                      : Failure{Failure::Code::toolFailed, "Tool result ID mismatch"};
                        failure.message = keep(failure.message);
                        output = R"({"status":"failed","effect":"unknown"})";
                    }
                }
                add(FunctionOutput{call.callId, output});
                if (overflow_)
                    return {limit, {}};
            }
            if (opts.scope.cancelled())
                return {cancelled, added()};
            if (failed)
                return {failure, added()};
            if (!hadCall)
                return {response, added()};
        }
    }
};
} // namespace stackchan::voice
