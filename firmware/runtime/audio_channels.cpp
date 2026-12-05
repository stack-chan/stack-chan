#include "audio_channels.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <thread>

using namespace stackchan::voice;

namespace {
sc_status status(Status result) {
    const auto* failure = std::get_if<Failure>(&result);
    if (!failure)
        return SC_OK;
    switch (*failure) {
    case Failure::device_busy:
        return SC_BUSY;
    case Failure::unsupported_capability:
        return SC_UNAVAILABLE;
    case Failure::resource_exhausted:
        return SC_LIMIT;
    default:
        return SC_IO;
    }
}
template <class T> bool read(const uint8_t* data, uint32_t size, T& request) {
    if (size != sizeof(request))
        return false;
    std::memcpy(&request, data, sizeof(request));
    return true;
}
} // namespace

ModAudioChannels::~ModAudioChannels() {
    reset();
}

uint32_t ModAudioChannels::id() {
    do {
        ++lastId_;
    } while (!lastId_ || std::find(leases_.begin(), leases_.end(), lastId_) != leases_.end() ||
             (job_ && (job_->id == lastId_ || job_->lease == lastId_)));
    return lastId_;
}

sc_status ModAudioChannels::suspendMedia() {
    if (!mediaPlaying())
        return SC_OK;
    media_->playing = false;
    media_->error = status(runtime_.release());
    return media_->error;
}

void ModAudioChannels::restoreMedia() {
    if (pending() || !media_ || media_->playing || media_->error != SC_OK)
        return;
    const auto outcome = status(runtime_.acquire(media_->budget));
    if (outcome == SC_BUSY)
        return; // Another host consumer may still own the physical output.
    media_->error = outcome;
    if (outcome != SC_OK)
        return;
    media_->error = status(runtime_.setVolume(media_->gain));
    media_->playing = media_->error == SC_OK;
    if (!media_->playing)
        runtime_.abortPlayback();
}

sc_status ModAudioChannels::stopMedia(bool discard) {
    const bool playing = mediaPlaying();
    media_.reset();
    return playing ? status(discard ? runtime_.abortPlayback() : runtime_.release()) : SC_OK;
}

sc_status ModAudioChannels::say(std::string_view text, bool rawOwned) {
    if (rawOwned || pending())
        return SC_BUSY;
    if (const auto paused = suspendMedia(); paused != SC_OK)
        return paused;
    auto outcome = runtime_.acquire(speechBudget);
    if (std::holds_alternative<std::monostate>(outcome)) {
        outcome = render_({runtime_}, text, {});
        const auto released = runtime_.release();
        if (status(outcome) == SC_OK)
            outcome = released;
    }
    restoreMedia();
    return status(outcome);
}

sc_status ModAudioChannels::start(Job& job, bool rawOwned) {
    if (rawOwned || pending())
        return SC_BUSY;
    if (!startWorker_)
        return SC_UNAVAILABLE;
    if (const auto paused = suspendMedia(); paused != SC_OK)
        return paused;
    if (const auto acquired = status(runtime_.acquire(speechBudget)); acquired != SC_OK) {
        restoreMedia();
        return acquired;
    }
    if (!startWorker_([](void* data) { run(*static_cast<Job*>(data)); }, &job)) {
        runtime_.abortPlayback();
        restoreMedia();
        return SC_LIMIT;
    }
    return SC_OK;
}

Status ModAudioChannels::playTone(const Job& job) {
    constexpr uint32_t sampleRate = 24000;
    constexpr uint32_t block = sampleRate / 50;
    std::array<int16_t, block> pcm{};
    const uint32_t count = job.tone.duration_ms * (sampleRate / 1000);
    uint32_t phase{};
    for (uint32_t offset = 0; offset < count;) {
        if (job.cancelled())
            return Failure::cancelled;
        const size_t part = std::min(block, count - offset);
        for (size_t i = 0; i < part; ++i) {
            const uint32_t edge = std::min({offset, count - 1 - offset, sampleRate / 200});
            pcm[i] = static_cast<int16_t>(6500.0 * edge / (sampleRate / 200) *
                                          std::sin(6.283185307179586 * phase / sampleRate));
            phase = (phase + job.tone.frequency_hz) % sampleRate;
            ++offset;
        }
        auto result = job.runtime.write({sampleRate, 1}, pcm.data(), part);
        if (status(result) != SC_OK)
            return result;
    }
    return success();
}

void ModAudioChannels::run(Job& job) {
    const auto cancelled = [&job]() { return job.cancelled(); };
    const auto result =
        cancelled()
            ? Status(Failure::cancelled)
            : (job.text ? job.render({job.runtime}, {job.text.get(), job.size}, cancelled) : playTone(job));
    const bool aborted = cancelled();
    const auto released =
        aborted || status(result) != SC_OK ? job.runtime.abortPlayback() : job.runtime.release();
    auto ended = status(result);
    if (aborted || ended == SC_OK)
        ended = status(released);
    const bool cancellationWon = job.state.exchange(RunState::finished) == RunState::cancelled;
    const uint32_t reason = ended != SC_OK    ? SC_AUDIO_FAILED
                            : cancellationWon ? SC_AUDIO_CANCELLED
                                              : SC_AUDIO_COMPLETED;
    job.end = {job.id, reason, ended};
    job.done.store(true, std::memory_order_release);
}

std::optional<sc_audio_end> ModAudioChannels::poll() {
    if (!job_ || !job_->done.load(std::memory_order_acquire))
        return {};
    auto end = job_->end;
    const bool notify = job_->text && leases_[SC_AUDIO_SPEECH] == job_->lease;
    job_.reset();
    restoreMedia();
    return notify ? std::optional<sc_audio_end>(end) : std::nullopt;
}

bool ModAudioChannels::Job::cancel() {
    auto running = RunState::running;
    return state.compare_exchange_strong(running, RunState::cancelled) || running == RunState::cancelled;
}

void ModAudioChannels::reset() {
    stopMedia(true);
    leases_.fill(0);
    if (!job_)
        return;
    job_->cancel();
    while (!job_->done.load(std::memory_order_acquire))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    job_.reset();
}

int32_t ModAudioChannels::call(uint32_t op, uint8_t* data, uint32_t size, bool rawOwned) {
    switch (op) {
    case SC_AUDIO_LEASE_OPEN: {
        sc_audio_lease request{};
        if (!read(data, size, request) || request.channel > SC_AUDIO_SFX || request.id)
            return SC_INVALID;
        auto& lease = leases_[request.channel];
        if (lease)
            return SC_BUSY;
        lease = request.id = id();
        std::memcpy(data, &request, sizeof(request));
        return SC_OK;
    }
    case SC_AUDIO_LEASE_CLOSE:
    case SC_AUDIO_LEASE_ABORT: {
        uint32_t token{};
        if (!read(data, size, token) || !token)
            return SC_INVALID;
        auto lease = std::find(leases_.begin(), leases_.end(), token);
        if (lease == leases_.end())
            return op == SC_AUDIO_LEASE_CLOSE ? SC_OK : SC_UNAVAILABLE;
        if (op == SC_AUDIO_LEASE_CLOSE)
            *lease = 0;
        if (lease == leases_.begin() + SC_AUDIO_MEDIA)
            return stopMedia(op == SC_AUDIO_LEASE_ABORT);
        // Aborting an already finished job on a valid lease is a no-op.
        // Do not change the result of an already finished job.
        if (job_ && job_->lease == token)
            job_->cancel();
        return SC_OK;
    }
    case SC_AUDIO_START_SAY:
    case SC_AUDIO_PLAY_SFX: {
        uint32_t token{};
        sc_audio_sfx tone{};
        if (op == SC_AUDIO_START_SAY) {
            if (size <= sizeof(token))
                return SC_INVALID;
            if (size - sizeof(token) > SC_AUDIO_SAY_MAX_BYTES)
                return SC_LIMIT;
            std::memcpy(&token, data, sizeof(token));
            if (!token || token != leases_[SC_AUDIO_SPEECH])
                return SC_UNAVAILABLE;
            if (std::memchr(data + sizeof(token), 0, size - sizeof(token)))
                return SC_INVALID;
        } else {
            if (!read(data, size, tone) || tone.frequency_hz < 40 || tone.frequency_hz > 6000 ||
                !tone.duration_ms || tone.duration_ms > SC_AUDIO_SFX_MAX_MS)
                return SC_INVALID;
            token = tone.id;
            if (!token || token != leases_[SC_AUDIO_SFX])
                return SC_UNAVAILABLE;
        }
        if (rawOwned || pending())
            return SC_BUSY;
        auto work = std::unique_ptr<Job>(new (std::nothrow) Job(runtime_, render_, token, id()));
        if (!work)
            return SC_LIMIT;
        if (op == SC_AUDIO_START_SAY) {
            work->size = size - sizeof(token);
            work->text.reset(new (std::nothrow) char[work->size]);
            if (!work->text)
                return SC_LIMIT;
            std::memcpy(work->text.get(), data + sizeof(token), work->size);
        } else {
            work->tone = tone;
        }
        const auto started = start(*work, rawOwned);
        if (started != SC_OK)
            return started;
        std::memcpy(data, &work->id, sizeof(work->id));
        job_ = std::move(work);
        return SC_OK;
    }
    case SC_AUDIO_MEDIA_START: {
        sc_audio_media_start request{};
        if (!read(data, size, request) || !request.id || request.bytes < 2 || !request.milliseconds)
            return SC_INVALID;
        if (request.bytes > SC_AUDIO_MAX_BUFFER_BYTES)
            return SC_LIMIT;
        if (request.id != leases_[SC_AUDIO_MEDIA])
            return SC_UNAVAILABLE;
        if (media_ || rawOwned)
            return SC_BUSY;
        media_.emplace(Media{{request.milliseconds, request.bytes}});
        restoreMedia();
        const auto outcome = media_->error != SC_OK          ? media_->error
                             : !pending() && !mediaPlaying() ? SC_BUSY
                                                             : SC_OK;
        if (outcome != SC_OK) {
            media_.reset();
            return outcome;
        }
        return SC_OK;
    }
    case SC_AUDIO_MEDIA_STATE: {
        sc_audio_media_state_read request{};
        if (!read(data, size, request))
            return SC_INVALID;
        if (!request.id || request.id != leases_[SC_AUDIO_MEDIA] || !media_)
            return SC_UNAVAILABLE;
        restoreMedia();
        if (media_->error != SC_OK)
            return media_->error;
        request.state = media_->playing ? SC_AUDIO_MEDIA_PLAYING : SC_AUDIO_MEDIA_PAUSED;
        std::memcpy(data, &request, sizeof(request));
        return SC_OK;
    }
    case SC_AUDIO_MEDIA_GAIN: {
        sc_audio_media_gain request{};
        if (!read(data, size, request) || !(request.gain >= 0 && request.gain <= 1))
            return SC_INVALID;
        if (!request.id || request.id != leases_[SC_AUDIO_MEDIA] || !media_)
            return SC_UNAVAILABLE;
        const auto applied = mediaPlaying() ? status(runtime_.setVolume(request.gain)) : SC_OK;
        if (applied == SC_OK)
            media_->gain = request.gain;
        return applied;
    }
    default:
        return SC_UNAVAILABLE;
    }
}
