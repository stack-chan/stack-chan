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
    case SC_LOCAL_TTS_MEMORY: return Failure::resource_exhausted;
    case SC_LOCAL_TTS_INVALID: case SC_LOCAL_TTS_UNAVAILABLE: return Failure::unsupported_capability;
    default: return Failure::provider_failed;
    }
}
inline size_t localSegment(std::string_view text) {
    auto n = std::min(text.size(), size_t(SC_LOCAL_TTS_MAX_TEXT_BYTES));
    if (n < text.size()) {
        while (n && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80) --n;
    }
    return n;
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
    // The inference workspace competes with I2S for internal DMA-capable RAM.
    // Reserve output before starting the worker, without sending a silent block.
    const auto prepared = speaker.runtime.preparePlayback({24000, 1});
    if (const auto* failure = std::get_if<Failure>(&prepared);
        failure && *failure != Failure::unsupported_capability)
        return *failure;
    bool submitted = false;
    const auto failure = [&](sc_local_tts_status code) -> voice::Status {
        if (cancelled()) return Failure::cancelled;
        if (code == SC_LOCAL_TTS_UNAVAILABLE && !submitted && fallback)
            return fallback(speaker, text, aborted);
        return localFailure(code);
    };
    for (size_t offset = 0; offset < text.size();) {
        if (cancelled()) return Failure::cancelled;
        const auto bytes = localSegment(text.substr(offset));
        if (!bytes) return Failure::unsupported_capability;
        sc_local_tts_stream* stream{};
        const auto result = sc_local_tts_start_preset(&platform, preset, text.data() + offset, bytes,
            {preset == SC_MAME ? 1 : 0, 1, 1, 42}, &stream);
        if (result != SC_LOCAL_TTS_OK) return failure(result);
        struct Owner {
            sc_local_tts_stream* stream;
            ~Owner() { sc_local_tts_stream_detach(stream); }
        } owner{stream};
        const auto begin = platform.now_us();
        for (;;) {
            if (cancelled()) return Failure::cancelled;
            if (platform.now_us() - begin >= 35000000) return Failure::deadline_exceeded;
            int16_t pcm[512];
            size_t count{};
            bool done{};
            const auto read = sc_local_tts_stream_read(stream, pcm, 512, &count, &done);
            if (read != SC_LOCAL_TTS_OK) return failure(read);
            if (count) {
                if (cancelled()) return Failure::cancelled;
                submitted = true;
                auto written = speaker.write({24000, 1}, pcm, count);
                if (std::holds_alternative<Failure>(written)) return written;
            } else if (!done) platform.sleep_ms(1);
            if (done) break;
        }
        offset += bytes;
    }
    return voice::success();
}
}
