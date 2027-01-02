#pragma once

#include "mod.hpp"

namespace stackchan::voice {
template<class T> struct View { const T* data{}; uint32_t size{}; };
template<class Event> struct Callback {
    void* user{};
    void (*deliver)(void*, const Event&){};
    void operator()(const Event& event) const { if (deliver) deliver(user,event); }
};
struct Scope {
    const bool* aborted{};
    bool cancelled() const { return aborted && *aborted; }
};

enum class Role : uint8_t { user, system, developer };
enum class ImageDetail { automatic, low, high };
struct InputContent {
    enum class Type { text, jpeg, png, imageUrl, rgb565le, rgb565be } type;
    Text text{};
    Bytes image{};
    uint32_t width = 0, height = 0;
    ImageDetail detail = ImageDetail::automatic;
};
struct InputMessage { Role role; View<InputContent> content; };
enum class Phase { unspecified, commentary, finalAnswer };
struct OutputContent {
    enum class Type { outputText, refusal } type;
    Text text;
};
struct OutputMessage { Text id; Phase phase; View<OutputContent> content; };
struct FunctionCall { Text id, callId, name, arguments; };
struct FunctionOutput { Text callId, output; };
// JSON payloads preserve the provider's schema and are borrowed by the callee.
struct ProviderItem { Text id, provider, valueJson; bool sequence{}; };
struct InputItem {
    enum class Type { inputMessage, outputMessage, functionCall, functionOutput, providerItem } type;
    union {
        InputMessage input;
        OutputMessage output;
        FunctionCall call;
        FunctionOutput functionOutput;
        ProviderItem provider;
    };
    constexpr InputItem() : type(Type::inputMessage), input{} {}
    constexpr InputItem(InputMessage v) : type(Type::inputMessage), input(v) {}
    constexpr InputItem(OutputMessage v) : type(Type::outputMessage), output(v) {}
    constexpr InputItem(FunctionCall v) : type(Type::functionCall), call(v) {}
    constexpr InputItem(FunctionOutput v) : type(Type::functionOutput), functionOutput(v) {}
    constexpr InputItem(ProviderItem v) : type(Type::providerItem), provider(v) {}
};
struct OutputItem {
    enum class Type { message, functionCall, providerItem } type;
    union { OutputMessage message; FunctionCall call; ProviderItem provider; };
    constexpr OutputItem() : type(Type::message), message{} {}
    constexpr OutputItem(OutputMessage v) : type(Type::message), message(v) {}
    constexpr OutputItem(FunctionCall v) : type(Type::functionCall), call(v) {}
    constexpr OutputItem(ProviderItem v) : type(Type::providerItem), provider(v) {}
};

struct Failure {
    enum class Code {
        unsupportedCapability, deviceBusy, cancelled, cancelledUnconfirmed, deadlineExceeded,
        inputOverrun, providerFailed, resourceExhausted, toolFailed
    } code;
    Text message;
};
template<class T> using ProviderResult = Result<T, Failure>;
using ProviderStatus = ProviderResult<Unit>;
struct PcmFormat { uint32_t sampleRate; uint8_t channels = 1; };
struct Transcript { Text utteranceId, text; bool final; };
template <> struct Callback<Transcript> {
    void* user{};
    void (*deliver)(void*, const Transcript&){};
    uint32_t owner{};
    void (*deliverOwned)(void*, uint32_t, const Transcript&){};
    void operator()(const Transcript& event) const {
        if (deliverOwned)
            deliverOwned(user, owner, event);
        else if (deliver)
            deliver(user, event);
    }
};
struct PlaybackCursor {
    enum class Basis { unknown, deviceClock, estimate } basis{};
    uint64_t renderedFrames{};
    uint32_t sampleRate{};
};
struct PlaybackReceipt {
    enum class State { played, interrupted, failed };
    Text outputId;
    uint32_t generation{};
    PlaybackCursor position;
    State state{};
};

// Sessions and returned views belong to the provider. close releases its lease.
// The synchronous PCM methods consume or fill borrowed, interleaved s16le samples.
struct AudioSink {
    virtual PcmFormat format() const = 0;
    virtual ProviderStatus write(View<int16_t>) = 0;
protected: ~AudioSink() = default;
};
struct AudioSource {
    virtual PcmFormat format() const = 0;
    // After endInput, zero is EOF. deviceBusy means PCM is pending; retry on a later tick.
    virtual ProviderResult<uint32_t> read(int16_t* samples, uint32_t capacity) = 0;
protected: ~AudioSource() = default;
};
struct Transcription {
    virtual AudioSink& input() = 0;
    virtual ProviderStatus finish() = 0;
    virtual void close() = 0;
protected: ~Transcription() = default;
};
struct STT {
    struct Options { Text utteranceId; PcmFormat format; Callback<Transcript> onTranscript; Scope scope{}; };
    virtual ProviderResult<Transcription*> open(const Options&) = 0;
protected: ~STT() = default;
};
struct Synthesis {
    virtual AudioSource& output() = 0;
    virtual ProviderStatus write(Text) = 0;
    virtual ProviderStatus flush() = 0;
    virtual ProviderStatus endInput() = 0;
    virtual void close() = 0;
protected: ~Synthesis() = default;
};
struct TTS {
    struct Capabilities {
        enum class Input { segmented, streaming } input;
        enum class Output { buffered, streaming } output;
    };
    struct Options { Text voice; PcmFormat format; Scope scope{}; };
    virtual Capabilities capabilities() const = 0;
    virtual ProviderResult<Synthesis*> open(const Options&) = 0;
protected: ~TTS() = default;
};
struct FunctionDefinition {
    Text name, description, parametersJson;
    enum class Strict { unspecified, no, yes } strict{};
};
struct ResponseRequest {
    Text instructions;
    View<InputItem> input;
    View<FunctionDefinition> tools;
    enum class ToolChoice { automatic, none, required } toolChoice{};
    uint32_t maxOutputTokens{};
};
struct ResponseEvent {
    enum class Type { outputTextDelta, functionCallArgumentsDelta } type;
    Text itemId, delta;
    Phase phase = Phase::unspecified;
};
struct ModelResponse {
    Text id;
    enum class Status { completed, incomplete } status;
    View<OutputItem> output;
    struct Usage { uint32_t inputTokens{}, outputTokens{}; };
    const Usage* usage{};
};
struct AgentRequest { View<InputItem> input; Text sessionId, turnId; };
struct AgentResult {
    enum class Status { completed, incomplete, cancelled, failed } status;
    View<InputItem> appended;
    union { ModelResponse response; Failure error; };
    constexpr AgentResult(ModelResponse r, View<InputItem> added)
        : status(r.status == ModelResponse::Status::completed ? Status::completed : Status::incomplete),
          appended(added), response(r) {}
    constexpr AgentResult(Failure f, View<InputItem> added)
        : status(f.code == Failure::Code::cancelled ? Status::cancelled : Status::failed),
          appended(added), error(f) {}
};
struct AgentOptions { Scope scope; Callback<ResponseEvent> onEvent; };
struct LLM {
    struct Capabilities { bool image, tools; };
    virtual Capabilities capabilities() const = 0;
    virtual ProviderResult<ModelResponse> createResponse(const ResponseRequest&, const AgentOptions&) = 0;
protected: ~LLM() = default;
};
struct Agent {
    virtual AgentResult run(const AgentRequest&, const AgentOptions&) = 0;
protected: ~Agent() = default;
};
struct ToolContext { Scope scope; Text sessionId, turnId, callId, delegationId; };
struct ToolSet {
    virtual View<FunctionDefinition> definitions() const = 0;
    virtual ProviderResult<FunctionOutput> execute(const FunctionCall&, const ToolContext&) = 0;
protected: ~ToolSet() = default;
};
struct TurnSignal {
    enum class Type { speechStart, speechEnd, turnReady } type;
    Text utteranceId;
};
struct TurnDetection {
    virtual void updateTranscript(const Transcript&) = 0;
    virtual void close() = 0;
protected: ~TurnDetection() = default;
};
struct TurnDetector {
    struct Options {
        AudioSource& audio;
        void* user;
        Text (*nextUtteranceId)(void*);
        Callback<TurnSignal> onSignal;
        Scope scope{};
    };
    virtual uint32_t preRollMs() const { return 0; }
    virtual ProviderResult<TurnDetection*> start(const Options&) = 0;
protected: ~TurnDetector() = default;
};
struct CascadedOptions { STT& stt; Agent& agent; TTS& tts; TurnDetector& turnDetector; Text voice; };
}
