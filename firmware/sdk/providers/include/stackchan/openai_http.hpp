#pragma once
#include "stackchan/voice_contracts.hpp"
#include "stackchan/web_json.hpp"

namespace stackchan::voice {
inline uint32_t textUnits(Text text) {
    if (text.size && !text.data)
        return UINT32_MAX;
    uint32_t units = 0;
    for (uint32_t i = 0; i < text.size;) {
        const auto first = static_cast<uint8_t>(text.data[i++]);
        if (first < 0x80) {
            ++units;
            continue;
        }
        const unsigned n = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (first < 0xc2 || first > 0xf4 || n > text.size - i)
            return UINT32_MAX;
        uint32_t value = first & (0x7f >> (n + 1));
        for (uint32_t j = 0; j < n; ++j) {
            const auto next = static_cast<uint8_t>(text.data[i++]);
            if ((next & 0xc0) != 0x80)
                return UINT32_MAX;
            value = (value << 6) | (next & 63);
        }
        if ((n == 2 && value < 0x800) || (n == 3 && value < 0x10000) || value > 0x10ffff ||
            (value >= 0xd800 && value <= 0xdfff))
            return UINT32_MAX;
        units += value >= 0x10000 ? 2 : 1;
    }
    return units;
}
inline bool apiKeyValid(Text key) {
    if (!key.data || !key.size || key.size > 2041)
        return false;
    for (uint32_t i = 0; i < key.size; ++i)
        if (static_cast<unsigned char>(key.data[i]) <= 32 || static_cast<unsigned char>(key.data[i]) >= 127)
            return false;
    return true;
}
template <size_t N>
Result<int32_t> openAiPost(Http::Request<N>& packet, Text url, Text key, Text type, Bytes body,
                           Http::Timeout timeout = Http::Timeout::perOperation) {
    if (!apiKeyValid(key))
        return Result<int32_t>::err(SC_INVALID);
    constexpr Text prefix = "Bearer ";
    const uint64_t offset = uint64_t(url.size) + type.size;
    const uint32_t length = prefix.size + key.size;
    if (offset + length + body.size > N)
        return Result<int32_t>::err(SC_LIMIT);
    packet.header = {
        uint32_t(Http::Method::post) | uint32_t(timeout), url.size, type.size, length, body.size, 0};
    detail::copy(packet.data, url.data, url.size);
    detail::copy(packet.data + url.size, type.data, type.size);
    auto* header = packet.data + offset;
    detail::copy(header, prefix.data, prefix.size);
    detail::copy(header + prefix.size, key.data, key.size);
    detail::copy(header + length, body.data, body.size);
    auto result =
        detail::call(SC_HTTP_OPEN, &packet, uint32_t(sizeof(packet.header) + offset + length + body.size))
            .map([&](Unit) { return packet.header.status; });
    auto* bytes = static_cast<volatile uint8_t*>(header);
    for (uint32_t i = 0; i < length; ++i)
        bytes[i] = 0;
    return result;
}
} // namespace stackchan::voice
