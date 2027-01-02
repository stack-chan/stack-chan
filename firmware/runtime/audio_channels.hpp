#pragma once

#include "stackchan/audio_channel_abi.h"
#include "stackchan/context.hpp"
#include "stackchan/mod_abi.h"

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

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
    int32_t call(uint32_t op, uint8_t* data, uint32_t size, RenderSpeech selected = nullptr);
    sc_status say(Speaker legacy, std::string_view text, RenderSpeech selected = nullptr);
    sc_status acquireRaw(stackchan::voice::MediaBudget budget);
    sc_status releaseRaw(bool discard = false);
    Runtime* rawOutput() const { return raw_ ? &raw_->runtime() : nullptr; }
    Runtime* mediaOutput() const { return mediaPlaying() ? &media_->output->runtime() : rawOutput(); }
    bool pending() const { return bool(job_); }
    bool mediaPlaying() const { return media_ && media_->output.has_value(); }
    void beginClose() { closing_ = true; }
    void beginSession() { closing_ = false; }

    // Transport can stay open while idle. Like MOD dispatch, it uses the
    // MOD task only; detach before handing a retired transport to a worker.
    // PCM requires begin() to pass the same admission as other MOD audio.
    class DockPort {
      public:
        DockPort(DockPort&& other) noexcept : owner_(std::exchange(other.owner_, nullptr)) {}
        DockPort(const DockPort&) = delete;
        bool begin(bool mic);
        bool read(int16_t* samples, unsigned count);
        bool write(const int16_t* samples, unsigned count, unsigned rate);
        bool finish(bool discard);
        void detach() { owner_ = nullptr; }

      private:
        friend class ModAudioChannels;
        explicit DockPort(ModAudioChannels& owner) : owner_(&owner) {}
        ModAudioChannels* owner_;
    };
    std::optional<DockPort> dockPort();
    std::optional<sc_audio_end> poll();
    void reset();

  private:
    enum class Use : uint8_t { raw, dock, media, resumeMedia, transient };
    class OutputLease {
      public:
        OutputLease(OutputLease&& other) noexcept : output_(std::exchange(other.output_, nullptr)) {}
        OutputLease(const OutputLease&) = delete;
        ~OutputLease() { finish(true); }
        Runtime& runtime() const { return *output_; }
        Status finish(bool discard);

      private:
        friend class ModAudioChannels;
        explicit OutputLease(Runtime& output) : output_(&output) {}
        Runtime* output_;
    };
    struct Media {
        stackchan::voice::MediaBudget budget;
        float gain = 1.0f;
        std::optional<OutputLease> output;
        sc_status error = SC_OK;
    };
    enum class RunState : uint8_t { running, cancelled, finished };
    struct Job {
        Job(RenderSpeech speech, uint32_t token, uint32_t operation)
            : render(speech), lease(token), id(operation) {}
        std::optional<OutputLease> output;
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
    sc_status acquireTransient(Runtime& runtime, std::optional<OutputLease>& lease);
    void restoreMedia();
    sc_status start(Job& job);
    bool permits(Use use) const;
    stackchan::voice::Outcome<OutputLease> acquireOutput(Use use, stackchan::voice::MediaBudget budget,
                                                         Runtime& runtime);
    stackchan::voice::Outcome<OutputLease> acquireOutput(Use use, stackchan::voice::MediaBudget budget) {
        return acquireOutput(use, budget, runtime_);
    }
    Status finishDock(bool discard);
    sc_status stopMedia(bool discard);

    Runtime& runtime_;
    RenderSpeech render_;
    StartWorker startWorker_;
    std::array<uint32_t, 3> leases_{};
    uint32_t lastId_{};
    bool closing_{};
    std::optional<OutputLease> raw_, dock_;
    std::optional<Media> media_;
    std::unique_ptr<Job> job_;
};
