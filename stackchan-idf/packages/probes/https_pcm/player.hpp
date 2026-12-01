#pragma once

#include "stackchan/mod.hpp"

namespace stackchan::streaming {
constexpr uint32_t sampleRate = 16000;
struct Report {
    uint32_t bytes{}, crc{};
    sc_frame_window render{};
    sc_audio_stats audio{};
    int32_t status{};
};
static_assert(sizeof(Report) == 80);
struct PcmStream {
    uint32_t prefix{};
    Http::Chunk<8192> chunk{};
    uint8_t carry{};
    bool hasCarry{};
    voice::MonoPcm<sampleRate / 2> startup{sampleRate,{}};
    uint32_t staged{};

    template<class Source>
    Result<bool> pump(Source& source, const voice::Speaker& speaker, Report& report) {
        auto read = source.read(chunk);
        if (read.isErr()) return Result<bool>::err(read.error());
        auto size = read.value().size;
        if (!size) {
            if (hasCarry || !source.complete(report.bytes)) return Result<bool>::err(SC_IO);
            if (staged > 0 && staged < sizeof(startup.samples)) {
                auto remaining = speaker.write(startup,staged / sizeof(int16_t));
                if (remaining.isErr()) return Result<bool>::err(remaining.error());
            }
            return Result<bool>::ok(false);
        }
        if (size > source.maxBytes - report.bytes) return Result<bool>::err(SC_LIMIT);
        auto crc = Http::crc32(chunk,size,report.crc);
        if (crc.isErr()) return Result<bool>::err(crc.error());
        report.crc = crc.value();
        report.bytes += size;

        // If the previous HTTP fragment ended mid-sample, the saved byte fits
        // immediately before the new fragment. The host accepts unaligned headers.
        auto* header = reinterpret_cast<uint8_t*>(this) + offsetof(PcmStream,chunk);
        if (hasCarry) {
            --header;
            header[sizeof(sc_pcm)] = carry;
            ++size;
        }
        hasCarry = size % 2;
        if (hasCarry) carry = header[sizeof(sc_pcm) + --size];
        if (!size) return Result<bool>::ok(true);
        if (staged < sizeof(startup.samples)) {
            if (staged + size < sizeof(startup.samples)) {
                detail::copy(reinterpret_cast<uint8_t*>(startup.samples) + staged,header + sizeof(sc_pcm),size);
                staged += size;
                return Result<bool>::ok(true);
            }
            auto start = speaker.write(startup,staged / sizeof(int16_t));
            if (start.isErr()) return Result<bool>::err(start.error());
            staged = sizeof(startup.samples);
        }
        return speaker.writePacked(sampleRate,header,sizeof(sc_pcm) + size).map([](Unit) { return true; });
    }
};
static_assert(offsetof(PcmStream,chunk) >= 1);
static_assert(sizeof(sc_http_read) == sizeof(sc_pcm));

template<class Source> class Player {
    Source& source;
    Text reportUrl;
    PcmStream pcm{};
    Report report{};
    Http::Request<512> request{};
    enum class Phase { idle, opening, streaming, draining, reporting };
    Phase phase = Phase::idle;
    bool streamOpen{}, leaseHeld{}, measuring{};
    uint32_t trials{};
public:
    constexpr Player(Source& source, Text reportUrl) : source(source), reportUrl(reportUrl) {}
    void retainError(Status status) {
        if (!report.status && status.isErr()) report.status = status.error();
    }
    void cleanup(StackchanContext& ctx) {
        if (streamOpen) { retainError(source.close()); streamOpen = false; }
        if (leaseHeld) { retainError(ctx.audio.speaker.runtime.release()); leaseHeld = false; }
        if (measuring) {
            auto window = ctx.ui.endFrameWindow();
            if (window.isOk()) report.render = window.value();
            else retainError(Status::err(window.error()));
            measuring = false;
        }

    }
    Status schedule(StackchanContext& ctx, Phase next, uint32_t delayMs = 1) {
        phase = next;
        return ctx.lifecycle.schedule(delayMs);
    }
    Status finish(StackchanContext& ctx, sc_status status) {
        report.status = status;
        return schedule(ctx,Phase::draining);
    }
    Status drain(StackchanContext& ctx) {
        const bool hadAudio = leaseHeld;
        cleanup(ctx);
        if (hadAudio) {
            auto stats = ctx.audio.speaker.runtime.playbackStats();
            if (stats.isOk()) report.audio = stats.value();
            else retainError(Status::err(stats.error()));
        }
        return schedule(ctx,Phase::reporting);
    }
    Status post(StackchanContext& ctx) {
        auto& http = ctx.connectivity.http;
        auto posted = http.open(request,Http::Method::post,reportUrl,"application/octet-stream",{},
                                {reinterpret_cast<const uint8_t*>(&report),sizeof(report)});
        if (posted.isErr()) return Status::err(posted.error());
        auto closed = http.close();
        if (closed.isErr()) return closed;
        if (posted.value() == 202 && trials < 3) return schedule(ctx,Phase::opening,300);
        if (posted.value() != 204 || report.status) return Status::err(SC_IO);
        phase = Phase::idle;
        return ctx.face.setEmotion(Emotion::happy);
    }
    Status begin(StackchanContext& ctx) {
        ++trials;
        report = {};
        pcm.hasCarry = false;
        pcm.staged = 0;
        auto opened = source.open();
        if (opened.isErr()) return finish(ctx,opened.error());
        streamOpen = true;
        auto acquired = ctx.audio.speaker.runtime.acquire({750,24000});
        if (acquired.isErr()) return finish(ctx,acquired.error());
        leaseHeld = true;
        auto gain = ctx.audio.speaker.runtime.setVolume(.75f);
        if (gain.isErr()) return finish(ctx,gain.error());
        auto start = ctx.ui.beginFrameWindow();
        if (start.isErr()) return finish(ctx,start.error());
        measuring = true;
        return schedule(ctx,Phase::streaming);
    }
    Status pump(StackchanContext& ctx) {
        for (int i = 0; i < 4; ++i) {
            auto active = pcm.pump(source,ctx.audio.speaker,report);
            if (active.isErr()) return finish(ctx,active.error());
            if (!active.value()) return finish(ctx,SC_OK);
        }
        return schedule(ctx,Phase::streaming);
    }
    Status tick(StackchanContext& ctx) {
        Status result = Status::ok({});
        switch (phase) {
            case Phase::idle: return result;
            case Phase::opening: result = begin(ctx); break;
            case Phase::streaming: result = pump(ctx); break;
            case Phase::draining: result = drain(ctx); break;
            case Phase::reporting: result = post(ctx); break;
        }
        if (result.isOk()) return result;
        cleanup(ctx);
        phase = Phase::idle;
        return ctx.face.setEmotion(Emotion::sad);
    }
    Status restart(StackchanContext& ctx) {
        if (phase != Phase::idle) return Status::ok({});
        trials = 0;
        auto clap = ctx.ui.setHandAnimation("clap");
        if (clap.isErr()) return clap;
        auto network = ctx.connectivity.wait(20000);
        if (network.isErr() || network.value() != NetworkState::connected) return ctx.face.setEmotion(Emotion::sad);
        auto started = schedule(ctx,Phase::opening);
        if (started.isOk()) return started;
        phase = Phase::idle;
        return ctx.face.setEmotion(Emotion::sad);
    }
    Status close(StackchanContext& ctx) {
        cleanup(ctx);
        return ctx.lifecycle.cancelTimer();
    }
};

template<auto& player> inline constexpr Mod mod{
    nullptr,
    [](StackchanContext& ctx) { return player.restart(ctx); },
    [](StackchanContext& ctx) { return player.restart(ctx); },
    [](StackchanContext& ctx) { return player.close(ctx); },
    nullptr,
    [](StackchanContext& ctx) { return player.tick(ctx); }
};
}
