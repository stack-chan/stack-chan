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
// Keep short phrase boundaries to limit model work and time to first PCM.
// This is an input policy, not a whole-output buffer requirement.
inline constexpr size_t localSpeechSegmentBytes = 128;
// Initial experimental watermark: half of the existing ring, not a second
// utterance buffer. Real-time acceptance must be evaluated on CoreS3.
inline constexpr size_t localSpeechPrefillSamples = SC_LOCAL_TTS_RING_SAMPLES / 2;
static_assert(localSpeechPrefillSamples && localSpeechPrefillSamples < SC_LOCAL_TTS_RING_SAMPLES);
enum class Delivery { awaiting, submitted };
constexpr bool mayFallback(Delivery phase, sc_local_tts_status code) {
    return phase == Delivery::awaiting && code == SC_LOCAL_TTS_UNAVAILABLE;
}
static_assert(mayFallback(Delivery::awaiting, SC_LOCAL_TTS_UNAVAILABLE));
static_assert(!mayFallback(Delivery::submitted, SC_LOCAL_TTS_UNAVAILABLE));
static_assert(!mayFallback(Delivery::awaiting, SC_LOCAL_TTS_FAILED));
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
using SpeechPrepare = voice::Status (*)(voice::AudioRuntime&, voice::PcmFormat);
inline voice::Status renderLocalSpeech(const sc_local_tts_platform& platform, sc_local_tts_preset preset,
                                      voice::Speaker speaker, std::string_view text,
                                      const std::function<bool()>& aborted, SpeechFallback fallback = nullptr, SpeechPrepare prepare = nullptr) {
    using voice::Failure;
    if (text.find('\0') != text.npos) return Failure::unsupported_capability;
    const auto cancelled = [&] { return aborted && aborted(); };
    if (cancelled()) return Failure::cancelled;
    if (text.empty()) return voice::success();
    Delivery delivered = Delivery::awaiting;
    const auto failure = [&](sc_local_tts_status code) -> voice::Status {
        if (cancelled()) return Failure::cancelled;
        if (mayFallback(delivered, code) && fallback) {
            // The local-only feeder was reserved but never submitted PCM.
            // Close just that physical playback before legacy lazy playback;
            // the enclosing OutputLease still owns the shared audio device.
            if (prepare) {
                const auto closed = speaker.runtime.drainPlayback();
                if (std::holds_alternative<Failure>(closed)) return closed;
                if (cancelled()) return Failure::cancelled;
            }
            return fallback(speaker, text, aborted);
        }
        return localFailure(code);
    };
    // The physical speaker reservation must precede inference allocation on
    // CoreS3. The enclosing job still owns the logical lease and final abort/drain.
    const auto prepared = prepare ? prepare(speaker.runtime, {24000, 1}) : speaker.runtime.preparePlayback({24000, 1});
    if (std::holds_alternative<Failure>(prepared)) return prepared;
    if (cancelled()) return Failure::cancelled;
    for (size_t offset = 0; offset < text.size();) {
        const auto bytes = localSegment(text.substr(offset));
        if (!bytes) return Failure::unsupported_capability;
        if (cancelled()) return Failure::cancelled;
        sc_local_tts_stream* stream{};
        const auto result = sc_local_tts_start_preset(&platform, preset, text.data() + offset, bytes,
            {preset == SC_MAME ? 1 : 0, 1, 1, 42}, &stream);
        if (result != SC_LOCAL_TTS_OK) return failure(result);
        sc_local_tts_status terminal = SC_LOCAL_TTS_OK;
        {
            struct Owner {
                sc_local_tts_stream* stream;
                ~Owner() { sc_local_tts_stream_detach(stream); }
            } owner{stream};
            auto ready = delivered == Delivery::awaiting ? localSpeechPrefillSamples : size_t(1);
            int16_t pcm[512];
            for (;;) {
                if (cancelled()) return Failure::cancelled;
                const auto read = sc_local_tts_stream_poll_ready(stream, pcm, 512, ready);
                switch (read.kind) {
                case SC_LOCAL_TTS_ERROR: terminal = read.status; break;
                case SC_LOCAL_TTS_END: break;
                case SC_LOCAL_TTS_PENDING: platform.sleep_ms(1); continue;
                case SC_LOCAL_TTS_SAMPLES:
                    if (cancelled()) return Failure::cancelled;
                    // Once any sample is submitted, fallback/retry would repeat
                    // speech. Treat all later producer/output failures as errors.
                    delivered = Delivery::submitted;
                    ready = 1;
                    if (auto written = speaker.write({24000, 1}, pcm, read.samples);
                        std::holds_alternative<Failure>(written)) return written;
                    continue;
                }
                break;
            }
        }
        if (terminal != SC_LOCAL_TTS_OK) return failure(terminal);
        // No physical drain/reopen between input segments. The same output lease
        // remains active; subsequent model setup can still create a boundary gap.
        offset += bytes;
    }
    return voice::success();
}
}
