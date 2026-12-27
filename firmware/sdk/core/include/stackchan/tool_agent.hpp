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
    char bytes_[TextBytes];
    unsigned count_{}, first_{}, partsUsed_{}, bytesUsed_{};
    bool overflow_{};

    Text keep(Text src) {
        if ((src.size && !src.data) || src.size > TextBytes - bytesUsed_) {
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
    void begin(const AgentRequest& request, const AgentOptions& opts) {
        request_ = request;
        options_ = opts;
        count_ = first_ = bytesUsed_ = partsUsed_ = round_ = 0;
        overflow_ = false;
        stage_ = Stage::request;
        if (request.input.size > MaxItems) {
            finish({limit_, {}});
            return;
        }
        for (unsigned i = 0; i < request.input.size; ++i)
            add(request.input.data[i]);
        first_ = count_;
        if (tools_.definitions().size && !model_.capabilities().tools)
            finish({{Failure::Code::unsupportedCapability, "Model does not accept tools"}, {}});
    }
    bool advance() {
        if (stage_ == Stage::done)
            return true;
        if (options_.scope.cancelled())
            return finish({cancelled_, added()});
        if (stage_ == Stage::request) {
            auto defs = tools_.definitions();
            const auto choice = defs.size && round_ == rounds_ ? ResponseRequest::ToolChoice::none
                                                               : ResponseRequest::ToolChoice::automatic;
            auto result = model_.createResponse({instructions_, {items_, count_}, defs, choice}, options_);
            if (options_.scope.cancelled())
                return finish({cancelled_, added()});
            if (result.isErr())
                return finish({result.error(), added()});
            response_ = result.value();
            stage_ = Stage::accept;
            return false;
        }
        if (stage_ == Stage::accept) {
            cursor_ = count_;
            const bool incomplete = response_.status == ModelResponse::Status::incomplete;
            unsigned calls = 0;
            for (unsigned i = 0; i < response_.output.size; ++i) {
                const auto& out = response_.output.data[i];
                if (!incomplete || out.type == OutputItem::Type::message)
                    append(out);
                if (!incomplete && out.type == OutputItem::Type::functionCall)
                    ++calls;
                if (overflow_ || calls > MaxItems - count_) {
                    count_ = cursor_;
                    return finish({limit_, added()});
                }
            }
            if (!calls)
                return finish({response_, added()});
            end_ = count_;
            failed_ = round_ >= rounds_;
            if (failed_)
                failure_ = {Failure::Code::resourceExhausted, "Tool round limit"};
            stage_ = Stage::tool;
            return false;
        }
        while (cursor_ < end_ && items_[cursor_].type != InputItem::Type::functionCall)
            ++cursor_;
        if (cursor_ == end_) {
            if (failed_)
                return finish({failure_, added()});
            ++round_;
            stage_ = Stage::request;
            return false;
        }
        const auto& call = items_[cursor_++].call;
        Text output = R"({"status":"not_executed"})";
        if (!failed_) {
            auto tool =
                tools_.execute(call, {options_.scope, request_.sessionId, request_.turnId, call.callId, {}});
            if (tool.isOk() && equal(call.callId, tool.value().callId))
                output = keep(tool.value().output);
            else {
                failed_ = true;
                failure_ = tool.isErr() ? tool.error()
                                        : Failure{Failure::Code::toolFailed, "Tool result ID mismatch"};
                failure_.message = keep(failure_.message);
                output = R"({"status":"failed","effect":"unknown"})";
            }
        }
        add(FunctionOutput{call.callId, output});
        if (overflow_)
            return finish({limit_, added()});
        return false;
    }
    AgentResult result() const { return result_; }
    AgentResult run(const AgentRequest& request, const AgentOptions& opts) override {
        begin(request, opts);
        while (!advance()) {
        }
        return result_;
    }

  private:
    enum class Stage : uint8_t { done, request, accept, tool };
    static constexpr Failure limit_{Failure::Code::resourceExhausted, "Agent context limit"};
    static constexpr Failure cancelled_{Failure::Code::cancelled, "Agent cancelled"};
    Stage stage_{};
    AgentRequest request_{};
    AgentOptions options_{};
    ModelResponse response_{};
    unsigned cursor_{}, end_{}, round_{};
    bool failed_{};
    Failure failure_{};
    AgentResult result_{cancelled_, {}};
    bool finish(AgentResult r) {
        result_ = r;
        stage_ = Stage::done;
        return true;
    }
};
} // namespace stackchan::voice
