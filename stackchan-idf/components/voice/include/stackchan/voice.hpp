#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace stackchan::voice {

enum class Failure { unsupported_capability, device_busy, cancelled, cancelled_unconfirmed,
                     deadline_exceeded, input_overrun, provider_failed, resource_exhausted, tool_failed };
template<class T> using Outcome = std::variant<T, Failure>;
using Status = Outcome<std::monostate>;
inline Status success() { return std::monostate{}; }

struct PcmFormat {
    uint32_t sampleRate;
    uint8_t channels;
};
struct MediaBudget {
    uint32_t maxBufferedMs = 250;
    size_t maxBufferedBytes = 24000;
};
Outcome<size_t> capacity(MediaBudget budget, PcmFormat format);
float pcmLevel(const uint8_t* bytes, size_t size);

class AudioSink {
public:
    virtual PcmFormat format() const = 0;
    virtual Status write(const uint8_t* bytes, size_t size) = 0;
    virtual ~AudioSink() = default;
};

// One media worker owns a link. write returns after the sink has consumed the bytes.
class MediaLink {
public:
    static Outcome<MediaLink> connect(PcmFormat source, AudioSink& sink, MediaBudget budget);
    Status write(const uint8_t* bytes, size_t size);
    Status done() const;
    void close();

private:
    MediaLink(AudioSink& sink, size_t limit, size_t frameBytes);
    AudioSink* sink_;
    size_t limit_;
    size_t frameBytes_;
    Status result_ = success();
};

enum class Role { user, system, developer };
enum class ImageDetail { automatic, low, high };
struct InputText { std::string text; };
struct EncodedImage {
    enum class Format { jpeg, png, rgb565le, rgb565be };
    Format format;
    std::vector<uint8_t> data;
    uint32_t width = 0, height = 0;
};
struct InputImage {
    std::variant<EncodedImage, std::string> image;
    ImageDetail detail = ImageDetail::automatic;
};
using InputContent = std::variant<InputText, InputImage>;
struct InputMessage { Role role; std::vector<InputContent> content; };

struct OutputText { std::string text; };
struct Refusal { std::string refusal; };
struct OutputMessage {
    enum class Phase { commentary, final_answer };
    std::string id;
    std::optional<Phase> phase;
    std::vector<std::variant<OutputText, Refusal>> content;
};
struct FunctionCall { std::string id, call_id, name, arguments; };
struct FunctionOutput { std::string call_id, output; };
struct ProviderItem { std::string id, provider, valueJson; };
using InputItem = std::variant<InputMessage, OutputMessage, FunctionCall, FunctionOutput, ProviderItem>;

enum class SubmitCompletion { playback, unavailable };
struct ConversationCapabilities {
    enum class Interruption { remote_cancel, local_only } interruption = Interruption::local_only;
    enum class HistoryRepair { truncate, annotate, restart } historyRepair = HistoryRepair::restart;
    bool textInput = false, imageInput = false;
    std::array<bool, 3> inputRoles = {true, false, false};
    enum class Reuse { reusable, restart_required } interruptionReuse = Reuse::restart_required;
    enum class TurnControl { client, provider } turnControl = TurnControl::client;
    SubmitCompletion submitCompletion = SubmitCompletion::unavailable;
};
enum class TurnStatus { completed, interrupted, failed };
struct TurnResult { std::string turnId; TurnStatus status; };
struct CompletionUnavailable {};
struct PlaybackSubmission {
    std::string id;
    // Called on a MOD worker when playback completion is required.
    std::function<Outcome<TurnResult>()> done;
};
using ConversationSubmission = std::variant<PlaybackSubmission, CompletionUnavailable>;
struct PlaybackCursor {
    enum class Basis { device_clock, estimate, unknown } basis = Basis::unknown;
    uint64_t renderedFrames = 0;
    uint32_t sampleRate = 0;
};
struct PlaybackReceipt {
    std::string outputId;
    uint32_t generation;
    PlaybackCursor position;
    enum class State { played, interrupted, failed } state;
};
struct AudioLevel {
    enum class Direction { input, output } direction;
    float value;
};
using LevelListener = std::function<void(AudioLevel)>;
struct Transcript { std::string utteranceId, text; bool final; };
struct TranscriptDelta { std::string streamId, delta; };
struct OutputTextDelta { std::string outputId, delta; };
struct TurnStarted { std::string turnId; };
struct ConversationError { std::string code; bool fatal; };
using ConversationEvent = std::variant<AudioLevel, Transcript, TranscriptDelta, OutputTextDelta,
                                       PlaybackReceipt, TurnStarted, TurnResult, ConversationError>;
using EventListener = std::function<void(const ConversationEvent&)>;

struct Interruption {
    std::vector<PlaybackReceipt> playback;
    enum class Remote { cancelled, continued, unknown } remote;
    enum class History { aligned, conservative, annotated, restart_required } history;
};
struct CloseOptions {
    enum class Mode { drain, abort } mode = Mode::abort;
    std::optional<uint32_t> timeoutMs = {};
};
struct CloseResult {
    enum class Reason { drained, aborted, drain_timeout } reason;
    enum class Finalization { confirmed, unknown, not_required } remoteFinalization;
};

struct PlaybackStats {
    uint32_t submittedFrames{}, outputFrames{}, outputSampleRate{};
    uint32_t underruns{}, longestGapUs{}, outputLevelQ15{}, peakLevelQ15{};
    bool active{};
};

struct VoiceTiming {
    uint64_t nowUs{}, lastInputUs{}, firstOutputUs{};
    uint64_t replyFirstFrameUs{}, replyLastFrameUs{}, replyMaxFrameGapUs{};
    uint32_t replyFrames{};
};

class AudioRuntime {
public:
    virtual Status acquire(MediaBudget, LevelListener onLevel = {}) = 0;
    virtual Status setInputEnabled(bool) = 0;
    virtual Status setVolume(float gain) = 0;
    virtual Status read(PcmFormat, int16_t*, size_t) = 0;
    virtual Status write(PcmFormat, const int16_t*, size_t) = 0;
    virtual PlaybackStats playbackStats() const { return {}; }
    virtual VoiceTiming timing() const { return {}; }
    virtual void framePresented() {}
    virtual Status release() = 0;
    virtual Status drainPlayback() { return Failure::unsupported_capability; }
    virtual Status abortPlayback() { return release(); }
    virtual ~AudioRuntime() = default;
};
struct Microphone {
    AudioRuntime& runtime;
    Status read(PcmFormat format, int16_t* samples, size_t count) const {
        return runtime.read(format, samples, count);
    }
};
struct Speaker {
    AudioRuntime& runtime;
    Status write(PcmFormat format, const int16_t* samples, size_t count) const {
        return runtime.write(format, samples, count);
    }
};

struct SessionOptions {
    AudioRuntime& media;
    const std::vector<InputItem>& history;
    EventListener onEvent;
};

class Conversation {
public:
    virtual const ConversationCapabilities& capabilities() const = 0;
    virtual Status open(const SessionOptions&) = 0;
    virtual Outcome<ConversationSubmission> submit(const InputMessage&) = 0;
    virtual Status setInputEnabled(bool) = 0;
    virtual Outcome<Interruption> interrupt() = 0;
    virtual Outcome<CloseResult> close(CloseOptions) = 0;
    virtual ~Conversation() = default;
};

struct PipelineOptions {
    Microphone microphone;
    Speaker speaker;
    Conversation& conversation;
    MediaBudget mediaBudget = {};
    bool microphoneMuted = false;
    std::vector<InputItem> history = {};
    EventListener onEvent = {};

};

// MOD calls are serialized on its worker. Ports outlive the pipeline and its close operation.
class ConversationPipeline {
public:
    static ConversationPipeline create(PipelineOptions options) { return ConversationPipeline(options); }
    explicit ConversationPipeline(PipelineOptions options);
    ConversationPipeline(const ConversationPipeline&) = delete;
    ConversationPipeline& operator=(const ConversationPipeline&) = delete;
    ~ConversationPipeline();
    const ConversationCapabilities& capabilities() const;
    Status start();
    Outcome<ConversationSubmission> submit(const InputMessage& message);
    Status setMicrophoneMuted(bool muted);
    Status setVolume(float gain);
    Outcome<Interruption> interrupt();
    Outcome<CloseResult> close(CloseOptions options = {});

private:
    struct EventState {
        EventListener listener;
        std::recursive_mutex delivery;
        bool active = true;
        std::atomic<bool> muted{false}, fatal{false};
        void emit(const ConversationEvent& event);
        void stop();
    };
    Status applyMute(bool muted);
    Status checkFatal();
    std::shared_ptr<EventState> events_;
    PipelineOptions options_;
    bool used_ = false, acquired_ = false, opened_ = false;
    std::optional<bool> appliedMute_;
    std::optional<float> volume_;
    std::optional<Outcome<CloseResult>> closed_;
};

}
