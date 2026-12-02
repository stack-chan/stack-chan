#pragma once
#include <stackchan/wakeword.hpp>

namespace stackchan::live {
class WakeListening {
  public:
    Status open(StackchanContext& ctx) {
        auto& runtime = ctx.audio.microphone.runtime;
        if (faulted_)
            return Status::err(SC_IO);
        auto acquired = runtime.acquire({100, 6400});
        if (acquired.isErr()) {
            faulted_ = acquired.error() != SC_BUSY;
            return acquired;
        }
        leased_ = true;
        auto opened = runtime.setInputEnabled(true);
        if (opened.isOk())
            opened = detector_.start();
        if (opened.isErr()) {
            auto released = close(ctx);
            return released.isErr() ? released : opened;
        }
        return opened;
    }
    bool listening() const { return leased_ && !faulted_; }
    bool faulted() const { return faulted_; }
    Result<bool> poll(StackchanContext& ctx) {
        frame_.sampleRate = 16000;
        auto read = ctx.audio.microphone.read(frame_);
        if (read.isErr())
            return Result<bool>::err(read.error());
        return detector_.detect({reinterpret_cast<const uint8_t*>(frame_.samples), sizeof(frame_.samples)});
    }
    Status close(StackchanContext& ctx) {
        auto closed = detector_.close();
        if (leased_) {
            auto release = ctx.audio.microphone.runtime.release();
            if (release.isOk())
                leased_ = false;
            else
                closed = release;
        }
        if (closed.isErr())
            faulted_ = true;
        return closed;
    }

  private:
    voice::WakeNet detector_;
    voice::MonoPcm<320> frame_{};
    bool leased_{}, faulted_{};
};
} // namespace stackchan::live
