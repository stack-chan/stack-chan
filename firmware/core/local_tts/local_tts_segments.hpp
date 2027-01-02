#pragma once
#include "local_tts.h"
#include <algorithm>
#include <string_view>
namespace stackchan::local_tts {
// Keep short phrase boundaries to limit model work and time to first PCM.
// This is an input policy, not a whole-output buffer requirement.
inline constexpr size_t localSpeechSegmentBytes = 128;
inline size_t localSegment(std::string_view text, size_t limit = localSpeechSegmentBytes) {
    auto n = std::min({text.size(), limit, size_t(SC_LOCAL_TTS_MAX_TEXT_BYTES)});
    if (n == text.size()) return n;
    while (n && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80) --n;
    size_t wordBoundary = 0;
    const auto firstContent = text.find_first_not_of(" \t\r\n");
    for (size_t i = n; i > firstContent && i; --i) {
        const char c = text[i - 1];
        if (c == '\n' || c == '!' || c == '?' || c == ';' ||
            (c == '.' && (i == text.size() || text[i] == ' ' || text[i] == '\n')))
            return i;
        if (i >= 3) {
            const auto suffix = text.substr(i - 3, 3);
            if (suffix == "。" || suffix == "！" || suffix == "？" || suffix == "、")
                return i;
        }
        if (!wordBoundary && (c == ' ' || c == '\t')) wordBoundary = i;
    }
    return wordBoundary ? wordBoundary : n;
}
}
