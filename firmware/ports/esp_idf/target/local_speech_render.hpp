#pragma once
#include "local_tts_models.h"
#include "local_tts_segments.hpp"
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
using stackchan::local_tts::localSegment;
using SpeechFallback = voice::Status (*)(voice::Speaker, std::string_view, const std::function<bool()>&);
using SpeechPrepare = voice::Status (*)(voice::AudioRuntime&, voice::PcmFormat);
inline voice::Status renderLocalSpeech(const sc_local_tts_platform& platform, sc_local_tts_preset preset,
                                      voice::Speaker speaker, std::string_view text,
                                      const std::function<bool()>& aborted, SpeechFallback fallback = nullptr, SpeechPrepare prepare = nullptr) {
    using voice::Failure;
    if (text.size()>SC_LOCAL_TTS_MAX_UTTERANCE_BYTES || text.find('\0') != text.npos) return Failure::unsupported_capability;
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
    sc_local_tts_stream* stream{};
    const auto result = sc_local_tts_start_utterance(&platform, preset, text.data(), text.size(),
        {preset == SC_MAME ? 1 : 0, 1, 1, 42}, &stream);
    if (result != SC_LOCAL_TTS_OK) return failure(result);
    struct Owner {
        sc_local_tts_stream* stream;
        ~Owner() { if (stream) sc_local_tts_stream_detach(stream); }
        void detach() { sc_local_tts_stream_detach(stream); stream=nullptr; }
    } owner{stream};
    auto ready = localSpeechPrefillSamples;
    int16_t pcm[512];
    for (;;) {
        if (cancelled()) return Failure::cancelled;
        const auto read = sc_local_tts_stream_poll_ready(stream, pcm, 512, ready);
        switch (read.kind) {
        case SC_LOCAL_TTS_ERROR: owner.detach(); return failure(read.status);
        case SC_LOCAL_TTS_END: return voice::success();
        case SC_LOCAL_TTS_PENDING: platform.sleep_ms(1); continue;
        case SC_LOCAL_TTS_SAMPLES:
            if (cancelled()) return Failure::cancelled;
            delivered = Delivery::submitted;
            ready = 1;
            if (auto written = speaker.write({24000, 1}, pcm, read.samples);
                std::holds_alternative<Failure>(written)) return written;
            continue;
        }
    }
}
}
