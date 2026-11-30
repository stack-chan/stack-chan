#include "stackchan/voice.hpp"

#include <algorithm>
#include <cmath>

namespace stackchan::voice {

Outcome<size_t> capacity(MediaBudget budget, PcmFormat format) {
    if (format.sampleRate == 0 || (format.channels != 1 && format.channels != 2))
        return Failure::unsupported_capability;
    const size_t frame = 2u * format.channels;
    const uint64_t timeFrames = uint64_t(format.sampleRate) * budget.maxBufferedMs / 1000;
    const size_t frames = static_cast<size_t>(std::min<uint64_t>(timeFrames, budget.maxBufferedBytes / frame));
    if (frames == 0) return Failure::resource_exhausted;
    return frames * frame;
}

float pcmLevel(const uint8_t* bytes, size_t size) {
    const size_t samples = size / 2;
    if (samples == 0) return 0;
    uint64_t sum = 0;
    for (size_t i = 0; i < samples; ++i) {
        const int word = bytes[2 * i] | (int(bytes[2 * i + 1]) << 8);
        sum += word < 32768 ? word : 65536 - word;
    }
    return static_cast<float>(double(sum) / (32768.0 * samples));
}

MediaLink::MediaLink(AudioSink& sink, size_t limit, size_t frameBytes)
    : sink_(&sink), limit_(limit), frameBytes_(frameBytes) {}

Outcome<MediaLink> MediaLink::connect(PcmFormat source, AudioSink& sink, MediaBudget budget) {
    const auto destination = sink.format();
    if (source.sampleRate != destination.sampleRate || source.channels != destination.channels)
        return Failure::unsupported_capability;
    const auto bytes = capacity(budget, source);
    if (const auto* failure = std::get_if<Failure>(&bytes)) return *failure;
    return MediaLink(sink, std::get<size_t>(bytes), source.channels * 2);
}

Status MediaLink::write(const uint8_t* bytes, size_t size) {
    if (!sink_) return Failure::cancelled;
    if (size > limit_) result_ = Failure::resource_exhausted;
    else if (size % frameBytes_ != 0 || (!bytes && size)) result_ = Failure::input_overrun;
    else result_ = sink_->write(bytes, size);
    if (std::holds_alternative<Failure>(result_)) close();
    return result_;
}
void MediaLink::close() { sink_ = nullptr; }
Status MediaLink::done() const { return sink_ ? Status(Failure::device_busy) : result_; }

void ConversationPipeline::EventState::emit(const ConversationEvent& event) {
    std::lock_guard<std::recursive_mutex> guard(delivery);
    if (!active) return;
    if (const auto* error = std::get_if<ConversationError>(&event); error && error->fatal) fatal = true;
    if (!listener) return;
    if (const auto* level = std::get_if<AudioLevel>(&event);
        level && level->direction == AudioLevel::Direction::input && muted.load()) {
        listener(AudioLevel{AudioLevel::Direction::input, 0});
    } else {
        listener(event);
    }
}

void ConversationPipeline::EventState::stop() {
    std::lock_guard<std::recursive_mutex> guard(delivery);
    active = false;
    if (listener) {
        listener(AudioLevel{AudioLevel::Direction::input, 0});
        listener(AudioLevel{AudioLevel::Direction::output, 0});
    }
}

ConversationPipeline::ConversationPipeline(PipelineOptions options)
    : events_(std::make_shared<EventState>()), options_(std::move(options)) {
    events_->listener = std::move(options_.onEvent);
    events_->muted = options_.microphoneMuted;
}

Status ConversationPipeline::checkFatal() {
    if (!events_->fatal.load()) return success();
    close();
    return Failure::provider_failed;
}
ConversationPipeline::~ConversationPipeline() { close(); }

const ConversationCapabilities& ConversationPipeline::capabilities() const {
    return options_.conversation.capabilities();
}

Status ConversationPipeline::applyMute(bool muted) {
    if (appliedMute_ == muted) return success();
    auto& runtime = options_.microphone.runtime;
    // Keep capture gated until both the backend and device agree to unmute.
    auto status = runtime.setInputEnabled(false);
    if (std::holds_alternative<Failure>(status)) return status;
    appliedMute_.reset();
    status = options_.conversation.setInputEnabled(!muted);
    if (std::holds_alternative<Failure>(status)) return status;
    if (!muted) {
        status = runtime.setInputEnabled(true);
        if (std::holds_alternative<Failure>(status)) return status;
    }
    appliedMute_ = muted;
    return success();
}

Status ConversationPipeline::start() {
    if (used_ || closed_) return Failure::device_busy;
    used_ = true;
    auto& runtime = options_.microphone.runtime;
    if (&runtime != &options_.speaker.runtime) return Failure::unsupported_capability;
    std::weak_ptr<EventState> events = events_;
    auto emit = [events](const ConversationEvent& event) {
        if (auto state = events.lock()) state->emit(event);
    };
    auto status = runtime.acquire(options_.mediaBudget, events_->listener ? LevelListener(emit) : LevelListener{});
    if (std::holds_alternative<Failure>(status)) return status;
    acquired_ = true;
    if (volume_) status = runtime.setVolume(*volume_);
    if (std::holds_alternative<std::monostate>(status) && options_.microphoneMuted)
        status = runtime.setInputEnabled(false);
    if (std::holds_alternative<std::monostate>(status)) {
        status = options_.conversation.open({runtime, options_.history, emit});
        opened_ = std::holds_alternative<std::monostate>(status);
    }
    if (opened_ && events_->fatal.load()) status = Failure::provider_failed;
    else if (opened_) status = applyMute(options_.microphoneMuted);
    if (std::holds_alternative<Failure>(status)) close();
    return status;
}

Outcome<ConversationSubmission> ConversationPipeline::submit(const InputMessage& message) {
    if (const auto status = checkFatal(); std::holds_alternative<Failure>(status)) return Failure::provider_failed;
    const auto& caps = capabilities();
    const size_t role = static_cast<size_t>(message.role);
    if (role >= caps.inputRoles.size() || !caps.inputRoles[role]) return Failure::unsupported_capability;
    for (const auto& part : message.content) {
        if (!(std::holds_alternative<InputText>(part) ? caps.textInput : caps.imageInput))
            return Failure::unsupported_capability;
    }
    if (closed_ || !opened_) return Failure::cancelled;
    return options_.conversation.submit(message);
}

Status ConversationPipeline::setMicrophoneMuted(bool muted) {
    if (closed_) return Failure::cancelled;
    if (const auto status = checkFatal(); std::holds_alternative<Failure>(status)) return status;
    events_->muted = muted;
    options_.microphoneMuted = muted;
    return opened_ ? applyMute(muted) : success();
}

Status ConversationPipeline::setVolume(float gain) {
    if (!(gain >= 0 && gain <= 1)) return Failure::unsupported_capability;
    if (closed_) return Failure::cancelled;
    if (const auto status = checkFatal(); std::holds_alternative<Failure>(status)) return status;
    volume_ = gain;
    return acquired_ ? options_.microphone.runtime.setVolume(gain) : success();
}

Outcome<Interruption> ConversationPipeline::interrupt() {
    if (const auto status = checkFatal(); std::holds_alternative<Failure>(status)) return Failure::provider_failed;
    if (!opened_ || closed_) return Failure::cancelled;
    auto result = options_.conversation.interrupt();
    auto* interruption = std::get_if<Interruption>(&result);
    if (interruption && interruption->history == Interruption::History::restart_required) {
        const auto stopped = close();
        if (const auto* failure = std::get_if<Failure>(&stopped)) return *failure;
    }
    return result;
}

Outcome<CloseResult> ConversationPipeline::close(CloseOptions options) {
    if (closed_) return *closed_;
    closed_ = CloseResult{CloseResult::Reason::aborted, CloseResult::Finalization::not_required};
    events_->stop();
    if (opened_) closed_ = options_.conversation.close(options);
    // An unconfirmed backend shutdown can still access the physical audio port.
    if (acquired_ && std::holds_alternative<CloseResult>(*closed_)) {
        auto& port = options_.microphone.runtime;
        const auto released = options.mode == CloseOptions::Mode::abort ? port.abortPlayback() : port.release();
        if (const auto* failure = std::get_if<Failure>(&released)) closed_ = *failure;
        acquired_ = false;
    }
    opened_ = false;
    return *closed_;
}

}
