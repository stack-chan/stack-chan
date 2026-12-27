#pragma once
#include "stackchan/tool_agent.hpp"
#include "tools.hpp"

namespace ai_stackchan {
class DialogueAgent final : public Agent {
    struct Turn {
        uint16_t entries;
        bool heard;
    };
    struct Entry {
        uint32_t offset, size;
        bool needsPlayback;
    };
    static constexpr unsigned maxItems = 64;
    Turn turns_[12]{};
    Entry entries_[maxItems]{};
    unsigned count_{}, turnCount_{};
    // Leave half the 64 KiB request for tools, instructions and the current turn.
    web::Buffer<32768> history_{web::ReserveBuffer{}};
    struct Merged {
        InputItem items[maxItems];
    };
    alignas(Merged) uint8_t mergedStorage_[sizeof(Merged)];
    Merged* merged_{};
    LLM& model_;
    ToolSet& tools_;
    alignas(ToolAgent<>) uint8_t storage_[sizeof(ToolAgent<>)];
    ToolAgent<>* agent_{};
    Text provider_;
    AgentRequest request_{};
    void dropOldest() {
        unsigned drop = turns_[0].entries;
        unsigned bytes = drop == count_ ? history_.text().size : entries_[drop].offset;
        history_.discardPrefix(bytes);
        count_ -= drop;
        for (unsigned i = 0; i < count_; ++i) {
            entries_[i] = entries_[i + drop];
            entries_[i].offset -= bytes;
        }
        --turnCount_;
        for (unsigned i = 0; i < turnCount_; ++i)
            turns_[i] = turns_[i + 1];
    }
    bool append(const InputItem& item) {
        for (;;) {
            auto at = history_.text().size;
            const bool encoded = count_ < maxItems && responses::item(history_, item, provider_);
            history_.byte(',');
            if (encoded && history_.good()) {
                bool heard =
                    item.type == InputItem::Type::outputMessage && item.output.phase != Phase::commentary;
                entries_[count_++] = {at, history_.text().size - at - 1, heard};
                return true;
            }
            history_.truncate(at);
            if (!turnCount_)
                return false;
            dropOldest();
        }
    }

  public:
    DialogueAgent(LLM& llm, ToolSet& tools, Text provider)
        : model_(llm), tools_(tools), provider_(provider) {}
    void reset() {
        turnCount_ = count_ = 0;
        history_.clear();
    }
    void played() {
        if (turnCount_)
            turns_[turnCount_ - 1].heard = true;
    }
    Status begin(const AgentRequest& req, const AgentOptions& options) {
        request_ = req;
        if (!merged_)
            merged_ = new (ResponsesPlacement{mergedStorage_}) Merged;
        unsigned n = 0, i = 0;
        Text run{};
        auto flush = [&] {
            if (run.size)
                merged_->items[n++] = ProviderItem{{}, provider_, run, true};
            run = {};
        };
        for (unsigned t = 0; t < turnCount_; ++t)
            for (unsigned j = 0; j < turns_[t].entries; ++j, ++i) {
                auto e = entries_[i];
                if (!turns_[t].heard && e.needsPlayback) {
                    flush();
                    continue;
                }
                if (!run.size)
                    run = {history_.text().data + e.offset, e.size};
                else
                    run.size += 1 + e.size;
            }
        flush();
        if (req.input.size > maxItems - n)
            return Status::err(SC_LIMIT);
        for (unsigned j = 0; j < req.input.size; ++j)
            merged_->items[n++] = req.input.data[j];
        if (!agent_)
            agent_ = new (ResponsesPlacement{storage_}) ToolAgent<>(model_, tools_, instructions, 4);
        agent_->begin({{merged_->items, n}, req.sessionId, req.turnId}, options);
        return Status::ok({});
    }
    bool advance() { return agent_->advance(); }
    AgentResult run(const AgentRequest&, const AgentOptions&) override {
        auto result = agent_->result();
        if (turnCount_ == 12)
            dropOldest();
        unsigned added = 0;
        auto store = [&](View<InputItem> v) {
            for (unsigned i = 0; i < v.size; ++i) {
                if (!append(v.data[i]))
                    return false;
                ++added;
            }
            return true;
        };
        if (!store(request_.input) || !store(result.appended)) {
            if (added) {
                count_ -= added;
                history_.truncate(entries_[count_].offset);
            }
            return {{Failure::Code::resourceExhausted, "Conversation history"}, {}};
        }
        turns_[turnCount_++] = {uint16_t(added), false};
        return result;
    }
};
} // namespace ai_stackchan
