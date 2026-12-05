#pragma once

#include "stackchan/audio_channel_abi.h"
#include "stackchan/context.hpp"
#include "stackchan/mod_abi.h"

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <string_view>

class ModAudioChannels {
  public:
    using Runtime = stackchan::voice::AudioRuntime;
    using Speaker = stackchan::voice::Speaker;
    using Status = stackchan::voice::Status;
    using RenderSpeech = Status (*)(Speaker, std::string_view, const std::function<bool()>&);

    // True transfers one invocation to the worker; false must not execute it.
    using StartWorker = bool (*)(void (*)(void*), void*);
    ModAudioChannels(Runtime& runtime, RenderSpeech render, StartWorker startWorker)
        : runtime_(runtime), render_(render), startWorker_(startWorker) {}
    ~ModAudioChannels();
    int32_t call(uint32_t op, uint8_t* data, uint32_t size, bool rawOwned);
    sc_status say(std::string_view text, bool rawOwned);
    bool pending() const { return bool(job_); }
    bool blocksRaw() const { return media_.has_value() || pending(); }
    bool mediaPlaying() const { return media_ && media_->playing; }
    std::optional<sc_audio_end> poll();
    void reset();

  private:
    struct Media {
        stackchan::voice::MediaBudget budget;
        float gain = 1.0f;
        bool playing = false;
        sc_status error = SC_OK;
    };
    enum class RunState : uint8_t { running, cancelled, finished };
    struct Job {
        Job(Runtime& output, RenderSpeech speech, uint32_t token, uint32_t operation)
            : runtime(output), render(speech), lease(token), id(operation) {}
        Runtime& runtime;
        RenderSpeech render;
        uint32_t lease, id;
        std::unique_ptr<char[]> text;
        size_t size{};
        sc_audio_sfx tone{};
        std::atomic<RunState> state{RunState::running};
        std::atomic<bool> done{false};
        bool cancel();
        bool cancelled() const { return state.load() == RunState::cancelled; }
        sc_audio_end end{};
    };
    static constexpr stackchan::voice::MediaBudget speechBudget{40, 2048};
    static void run(Job& job);
    static Status playTone(const Job& job);
    uint32_t id();
    sc_status suspendMedia();
    void restoreMedia();
    sc_status start(Job& job, bool rawOwned);
    sc_status stopMedia(bool discard);

    Runtime& runtime_;
    RenderSpeech render_;
    StartWorker startWorker_;
    std::array<uint32_t, 3> leases_{};
    uint32_t lastId_{};
    std::optional<Media> media_;
    std::unique_ptr<Job> job_;
};
