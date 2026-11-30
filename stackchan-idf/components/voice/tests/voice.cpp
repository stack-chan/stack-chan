#include "stackchan/voice.hpp"

#include "../capture_sequence.hpp"

#include <cassert>
#include <deque>
#include <limits>
#include <future>
#include <thread>

#include "test_ports.hpp"

using namespace stackchan::voice;
using namespace stackchan::voice::test;

struct Sink : AudioSink {
    std::vector<uint8_t> received;
    PcmFormat format() const override { return {24000, 2}; }
    Status write(const uint8_t* bytes, size_t count) override {
        received.insert(received.end(), bytes, bytes + count);
        return success();
    }
};

int main() {
    CaptureSequence capture;
    capture.configure(8);
    std::deque<std::pair<int16_t*, size_t>> pending;
    int16_t produced = 0, consumed = 0;
    auto record = [&](int16_t* destination, size_t count) {
        if (pending.size() == 2) {
            auto oldest = pending.front();
            pending.pop_front();
            for (size_t i = 0; i < oldest.second; ++i) oldest.first[i] = ++produced;
            capture.completed(oldest.first + oldest.second, 1000000 + produced * 1000);
        }
        pending.emplace_back(destination, count);
        return true;
    };
    for (size_t count : {1, 1, 4, 2, 10, 1, 48, 0, 3, 2}) {
        std::vector<int16_t> samples(count);
        assert(capture.read(samples.data(), count, record));
        for (auto sample : samples) assert(sample == ++consumed);
        assert(capture.endUs(1000) == uint64_t(1000000 + consumed * 1000));
    }

    Runtime device;
    Backend backend;
    const InputMessage message{Role::user, {InputText{"hello"}}};
    {
        auto pipe = ConversationPipeline::create({{device}, {device}, backend});
        assert(std::get<Failure>(pipe.submit(message)) == Failure::cancelled);
        assert(std::get<Failure>(pipe.setVolume(std::numeric_limits<float>::quiet_NaN())) == Failure::unsupported_capability);
        pipe.setVolume(0.4f);
        pipe.setMicrophoneMuted(true);
        assert(std::holds_alternative<std::monostate>(pipe.start()));
        assert(device.leases == 1 && device.volume == 0.4f && !device.enabled.back() && !backend.enabled.back());
        assert(std::get<Failure>(pipe.start()) == Failure::device_busy);
        pipe.setMicrophoneMuted(false);
        assert(device.enabled.back() && backend.enabled.back());
        assert(std::get<Failure>(pipe.submit({Role::system, message.content})) == Failure::unsupported_capability);
        assert(std::get<Failure>(pipe.submit({Role::user, {InputImage{std::string("image")}}})) == Failure::unsupported_capability);
        auto submission = std::get<PlaybackSubmission>(std::get<ConversationSubmission>(pipe.submit(message)));
        assert(std::get<Failure>(submission.done()) == Failure::deadline_exceeded);
        backend.played = true;
        assert(std::get<TurnResult>(submission.done()).turnId == submission.id);
        auto receipt = std::get<CloseResult>(pipe.close({CloseOptions::Mode::drain, 5000}));
        assert(receipt.reason == CloseResult::Reason::drained && backend.lastClose.timeoutMs == 5000);
        assert(std::get<CloseResult>(pipe.close()).reason == receipt.reason && device.leases == 0);
        assert(std::get<Failure>(pipe.setMicrophoneMuted(false)) == Failure::cancelled);
    }
    assert(backend.closes == 1 && !device.aborted);
    {
        Runtime other;
        auto pipe = ConversationPipeline::create({{device}, {other}, backend});
        assert(std::get<Failure>(pipe.start()) == Failure::unsupported_capability && device.leases == 0);
    }
    {
        auto pipe = ConversationPipeline::create({{device}, {device}, backend});
        backend.openFails = true;
        assert(std::get<Failure>(pipe.start()) == Failure::provider_failed && device.leases == 0);
        backend.openFails = false;
    }
    {
        auto pipe = ConversationPipeline::create({{device}, {device}, backend});
        pipe.start();
        assert(std::holds_alternative<Interruption>(pipe.interrupt()) && device.leases == 0 && device.aborted);
        assert(std::get<Failure>(pipe.submit(message)) == Failure::cancelled);
    }
    {
        auto pipe = ConversationPipeline::create({{device}, {device}, backend});
        pipe.start();
        backend.closeFails = true;
        assert(std::get<Failure>(pipe.close()) == Failure::cancelled_unconfirmed);
    }
    assert(device.leases == 1);
    {
        Runtime audio;
        Backend provider;
        std::vector<ConversationEvent> seen;
        const InputMessage history{Role::system, {InputText{"short replies"}}};
        auto pipe = ConversationPipeline::create({{audio}, {audio}, provider, {}, true, {history},
            [&](const ConversationEvent& event) { seen.push_back(event); }});
        pipe.start();
        assert(std::get<InputMessage>(provider.receivedHistory.at(0)).role == Role::system);
        audio.level({AudioLevel::Direction::input, 0.7f});
        assert(std::get<AudioLevel>(seen.back()).value == 0);
        pipe.setMicrophoneMuted(false);
        audio.level({AudioLevel::Direction::input, 0.7f});
        assert(std::get<AudioLevel>(seen.back()).value == 0.7f);
        provider.emit(TurnStarted{"one"});
        assert(std::get<TurnStarted>(seen.back()).turnId == "one");
        provider.emit(Transcript{"utterance", "hello", true});
        assert(std::get<Transcript>(seen.back()).final);
        provider.emit(ConversationError{"transport", true});
        assert(std::holds_alternative<ConversationError>(seen.back()));
        assert(std::get<Failure>(pipe.submit(message)) == Failure::provider_failed);
        assert(audio.leases == 0 && std::get<AudioLevel>(seen.back()).value == 0);
        auto count = seen.size();
        provider.emit(TurnStarted{"late"});
        assert(seen.size() == count);
    }
    {
        Runtime audio;
        Backend provider;
        std::promise<void> listening, resume, closing;
        auto gate = resume.get_future();
        std::vector<ConversationEvent> seen;
        auto pipe = ConversationPipeline::create({{audio}, {audio}, provider, {}, false, {},
            [&](const ConversationEvent& event) {
                if (std::holds_alternative<TurnStarted>(event)) {
                    listening.set_value();
                    gate.wait();
                }
                seen.push_back(event);
            }});
        pipe.start();
        std::thread producer([&] { provider.emit(TurnStarted{"in progress"}); });
        listening.get_future().wait();
        auto shutdown = std::async(std::launch::async, [&] {
            closing.set_value();
            return pipe.close();
        });
        closing.get_future().wait();
        assert(shutdown.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout);
        resume.set_value();
        producer.join();
        assert(std::holds_alternative<CloseResult>(shutdown.get()));
        assert(seen.size() == 3 && std::holds_alternative<TurnStarted>(seen.front()));
        assert(std::get<AudioLevel>(seen.back()).direction == AudioLevel::Direction::output);
    }
    {
        Runtime audio;
        Backend provider;
        auto pipe = ConversationPipeline::create({{audio}, {audio}, provider});
        assert(std::holds_alternative<std::monostate>(pipe.start()));
        audio.releaseStatus = Failure::deadline_exceeded;
        auto closed = pipe.close({CloseOptions::Mode::drain, 5000});
        assert(std::get<Failure>(closed) == Failure::deadline_exceeded && audio.leases == 0);
        assert(std::get<Failure>(pipe.close()) == Failure::deadline_exceeded);
    }
    Sink sink;
    const uint8_t samples[] = {0, 128, 0, 0, 0, 64, 0, 64};
    assert(pcmLevel(samples, 8) == 0.5f);
    assert(std::get<size_t>(capacity({1, 4096}, sink.format())) == 96);
    assert(std::get<size_t>(capacity({1000, 9}, sink.format())) == 8);
    assert(std::get<Failure>(MediaLink::connect({16000, 2}, sink, {})) == Failure::unsupported_capability);
    auto link = std::get<MediaLink>(MediaLink::connect(sink.format(), sink, {250, 8}));
    assert(std::holds_alternative<std::monostate>(link.write(samples, 8)) && sink.received.size() == 8);
    assert(std::get<Failure>(link.write(samples, 12)) == Failure::resource_exhausted);
    assert(std::get<Failure>(link.done()) == Failure::resource_exhausted);
    assert(std::get<Failure>(link.write(samples, 4)) == Failure::cancelled);
}
