#include "../local_tts_esp.h"
#include "../../../ports/esp_idf/target/local_speech_host.h"
#include "stackchan/local_speech_tts.hpp"
#include "stackchan/cascaded_conversation.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

static std::thread worker;
static bool spawn(void (*run)(void *), void *arg) {
    assert(!worker.joinable());
    worker = std::thread(run, arg);
    return true;
}
static void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, std::malloc, std::free, nullptr};
static unsigned drains{}, aborts{};
int32_t stackchan_call(uint32_t op, void *bytes, uint32_t size) {
    if (op == SC_AUDIO_DRAIN) {++drains; return SC_OK;}
    if (op == SC_AUDIO_ABORT) {++aborts; return SC_OK;}
    return sc_local_speech_host_call(op, static_cast<uint8_t *>(bytes), size);
}
namespace {
using namespace stackchan::voice;
struct FakeSTT : STT {
    ProviderResult<Transcription*> open(const Options&) override { return ProviderResult<Transcription*>::err({Failure::Code::unsupportedCapability, "unused"}); }
};
struct FakeAgent : Agent {
    AgentResult run(const AgentRequest&, const AgentOptions&) override {
        static const OutputContent content{OutputContent::Type::outputText, "こんにちは。"};
        static const OutputItem item{OutputMessage{"test", Phase::finalAnswer, {&content,1}}};
        return {{"test", ModelResponse::Status::completed,{&item,1}}, {}};
    }
};
void checkConversation() {
    FakeSTT stt;
    FakeAgent agent;
    LocalSpeechTTS tts;
    CascadedConversation conversation(stt, agent, tts);
    assert(conversation.open({}).isOk());
    const InputContent input{InputContent::Type::text,"hello"};
    auto first=conversation.submit({Role::user,{&input,1}});
    assert(first.isOk() && conversation.collectAgent().isOk());
    assert(conversation.openReply("default", {24000,1}).isOk());
    assert(conversation.writeReply().isOk() && conversation.sealReply().isOk());
    int16_t pcm[512];
    bool pending=false;
    auto deadline=nowUs()+5000000;
    for (;;) {
        assert(nowUs()<deadline);
        const auto result=conversation.readReply(pcm,512);
        if (result.isErr()) { assert(result.error()==SC_BUSY); pending=true; assert(first.value().done().error()==SC_BUSY); sleepMs(1); continue; }
        if (!result.value()) break;
    }
    assert(pending && first.value().done().error()==SC_BUSY && !drains);
    assert(conversation.drainTurn().isOk() && drains==1 && first.value().done().value().status==TurnStatus::completed);
    worker.join();
    auto second=conversation.submit({Role::user,{&input,1}});
    assert(second.isOk() && conversation.collectAgent().isOk());
    assert(conversation.openReply("default",{24000,1}).isOk() && conversation.writeReply().isOk() && conversation.sealReply().isOk());
    assert(conversation.interrupt().isOk() && aborts==1 && second.value().done().value().status==TurnStatus::interrupted);
    worker.join();
    assert(conversation.close({}).isOk());
    std::puts("Cascaded conversation actual model: pending not EOF, drain, completion, second-turn interrupt passed");
}
}
int main() {
    checkConversation();
    using namespace stackchan::voice;
    LocalSpeechTTS first, second;
    bool aborted = false;
    const TTS::Options options{"default", {24000, 1}, {&aborted}};
    int16_t pcm[512];
    auto opened = first.open(options);
    assert(opened.isOk());
    auto& speech = *opened.value();
    assert(first.open(options).error().code == Failure::Code::deviceBusy);
    assert(speech.write("こんにちは。").isOk());
    assert(speech.endInput().isOk());
    auto other = second.open(options);
    assert(other.isOk());
    assert(other.value()->write("第二の会話").isOk());
    assert(other.value()->endInput().error().code == Failure::Code::deviceBusy);
    other.value()->close();
    uint32_t count = 0;
    bool pending = false;
    auto deadline = nowUs() + 5000000;
    for (;;) {
        assert(nowUs() < deadline);
        auto result = speech.output().read(pcm, 512);
        if (result.isErr()) {
            assert(result.error().code == Failure::Code::deviceBusy);
            pending = true;
            sleepMs(1);
            continue;
        }
        if (!result.value()) break;
        count += result.value();
    }
    assert(count > 0 && pending);
    speech.close();
    worker.join();
    auto next = second.open(options);
    assert(next.isOk());
    assert(next.value()->write("キャンセル").isOk());
    assert(next.value()->endInput().isOk());
    aborted = true;
    assert(next.value()->output().read(pcm, 512).error().code == Failure::Code::cancelled);
    next.value()->close();
    worker.join();
    aborted = false;
    assert(second.open(options).isOk());
    auto empty = second.open(options);
    assert(empty.isErr());
    // Scope shutdown after the interrupted session must not strand the native lease.
    std::puts("local speech TTS: pending, EOF, double conversation, cancellation, reopen passed");
}