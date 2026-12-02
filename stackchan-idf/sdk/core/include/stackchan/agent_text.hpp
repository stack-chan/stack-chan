#pragma once
#include "voice_contracts.hpp"

namespace stackchan::voice {
enum class OversizeSingleText : uint8_t { fail, borrow };

inline ProviderResult<Text> outputText(const ModelResponse& response, char* storage, uint32_t capacity,
                                       OversizeSingleText single = OversizeSingleText::fail) {
    using Reply = ProviderResult<Text>;
    auto invalid = [] { return Reply::err({Failure::Code::providerFailed, "Invalid output content"}); };
    auto full = [] { return Reply::err({Failure::Code::resourceExhausted, "Response text buffer full"}); };
    if (response.output.size && !response.output.data)
        return invalid();
    uint32_t bytes{};
    Text first{};
    for (uint32_t i = 0; i < response.output.size; ++i) {
        const auto& item = response.output.data[i];
        if (item.type != OutputItem::Type::message || item.message.phase == Phase::commentary)
            continue;
        const auto content = item.message.content;
        if (content.size && !content.data)
            return invalid();
        for (uint32_t j = 0; j < content.size; ++j) {
            const auto& part = content.data[j];
            if (!part.text.size)
                continue;
            if (!part.text.data ||
                (part.type != OutputContent::Type::outputText && part.type != OutputContent::Type::refusal))
                return invalid();
            if (!bytes)
                first = part.text;
            if (part.text.size > UINT32_MAX - bytes)
                return full();
            bytes += part.text.size;
        }
    }
    if (!bytes)
        return Reply::ok({});
    if (bytes > capacity || !storage) {
        if (single == OversizeSingleText::borrow && first.size == bytes)
            return Reply::ok(first);
        return full();
    }
    uint32_t offset{};
    for (uint32_t i = 0; i < response.output.size; ++i) {
        const auto& item = response.output.data[i];
        if (item.type != OutputItem::Type::message || item.message.phase == Phase::commentary)
            continue;
        for (uint32_t j = 0; j < item.message.content.size; ++j) {
            const auto& part = item.message.content.data[j];
            if (part.text.size)
                detail::copy(storage + offset, part.text.data, part.text.size);
            offset += part.text.size;
        }
    }
    return Reply::ok({storage, bytes});
}
} // namespace stackchan::voice
