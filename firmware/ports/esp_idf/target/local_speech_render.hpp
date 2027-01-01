#pragma once
#include "local_tts_models.h"
#include "stackchan/audio_runtime.hpp"
#include <algorithm>
#include <string_view>

namespace stackchan::speech {
inline voice::Status localFailure(sc_local_tts_status status) {
    using voice::Failure;
    switch (status) {
    case SC_LOCAL_TTS_OK: return voice::success();
    case SC_LOCAL_TTS_BUSY: return Failure::device_busy;
    case SC_LOCAL_TTS_CANCELLED: return Failure::cancelled;
    case SC_LOCAL_TTS_MEMORY: case SC_LOCAL_TTS_OUTPUT_LIMIT: return Failure::resource_exhausted;
    case SC_LOCAL_TTS_INVALID: case SC_LOCAL_TTS_UNAVAILABLE: return Failure::unsupported_capability;
    default: return Failure::provider_failed;
    }
}
// Start with a conservative 128-byte segment; actual sample count is checked
// by the fixed PCM budget, and only an unplayed overflowing segment is retried.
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
using SpeechFallback = voice::Status (*)(voice::Speaker, std::string_view, const std::function<bool()>&);
inline voice::Status renderLocalSpeech(const sc_local_tts_platform& platform, sc_local_tts_preset preset,
                                      voice::Speaker speaker, std::string_view text,
                                      const std::function<bool()>& aborted, SpeechFallback fallback = nullptr) {
    using voice::Failure;
    if (text.find('\0') != text.npos) return Failure::unsupported_capability;
    const auto cancelled = [&] { return aborted && aborted(); };
    if (cancelled()) return Failure::cancelled;
    if (text.empty()) return voice::success();
    bool submitted = false;
    const auto failure = [&](sc_local_tts_status code) -> voice::Status {
        if (cancelled()) return Failure::cancelled;
        if (code == SC_LOCAL_TTS_UNAVAILABLE && !submitted && fallback)
            return fallback(speaker, text, aborted);
        return localFailure(code);
    };
    for (size_t offset = 0; offset < text.size();) {
        if (cancelled()) return Failure::cancelled;
        auto bytes = localSegment(text.substr(offset));
        if (!bytes) return Failure::unsupported_capability;
        for (unsigned retry = 0;; ++retry) {
            if (cancelled()) return Failure::cancelled;
            sc_local_tts_stream* stream{};
            const auto result = sc_local_tts_start_preset_buffered(&platform, preset, text.data() + offset, bytes,
                {preset == SC_MAME ? 1 : 0, 1, 1, 42}, &stream);
            if (result != SC_LOCAL_TTS_OK) return failure(result);
            sc_local_tts_status terminal = SC_LOCAL_TTS_OK;
            bool playing = false;
            {
                struct Owner {
                    sc_local_tts_stream* stream;
                    ~Owner() { sc_local_tts_stream_detach(stream); }
                } owner{stream};
                const auto begin = platform.now_us();
                for (;;) {
                    if (cancelled()) return Failure::cancelled;
                    if (!playing && platform.now_us() - begin >= 35000000)
                        return Failure::deadline_exceeded;
                    int16_t pcm[512];
                    size_t count{};
                    bool done{};
                    const auto read = sc_local_tts_stream_read(stream, pcm, 512, &count, &done);
                    if (read != SC_LOCAL_TTS_OK) { terminal = read; break; }
                    if (count) {
                        if (cancelled()) return Failure::cancelled;
                        if (!playing) {
                            // Buffered PCM is exposed only after the model and its workspace
                            // are destroyed. Retain the logical lease but reserve DMA now.
                            const auto prepared = speaker.runtime.preparePlayback({24000, 1});
                            if (const auto* failure = std::get_if<Failure>(&prepared);
                                failure && *failure != Failure::unsupported_capability)
                                return *failure;
                            if (cancelled()) return Failure::cancelled;
                        }
                        playing = submitted = true;
                        auto written = speaker.write({24000, 1}, pcm, count);
                        if (std::holds_alternative<Failure>(written)) return written;
                    } else if (!done) platform.sleep_ms(1);
                    if (done) break;
                }
            }
            if (terminal == SC_LOCAL_TTS_OK) {
                // Release the physical output before another segment's model allocations.
                // The enclosing speech job still owns the logical lease and final drain.
                if (playing && offset + bytes < text.size()) {
                    if (cancelled()) return Failure::cancelled;
                    const auto drained = speaker.runtime.drainPlayback();
                    if (const auto* failure = std::get_if<Failure>(&drained);
                        failure && *failure != Failure::unsupported_capability)
                        return *failure;
                    if (cancelled()) return Failure::cancelled;
                }
                break;
            }
            if (terminal != SC_LOCAL_TTS_OUTPUT_LIMIT) return failure(terminal);
            // The buffered mode exposes no partial output on overflow.
            const auto smaller = localSegment(text.substr(offset, bytes), bytes / 2);
            if (retry >= 6 || !smaller || smaller >= bytes) return Failure::resource_exhausted;
            bytes = smaller;
        }
        offset += bytes;
    }
    return voice::success();
}
}
