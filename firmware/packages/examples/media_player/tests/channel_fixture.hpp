#pragma once

#include "stackchan/audio_channel_abi.h"

#include <cstdint>
#include <memory>
#include <optional>

class ChannelFixture {
  public:
    ChannelFixture();
    ~ChannelFixture();
    int32_t call(uint32_t op, void* data, uint32_t size, bool rawOwned);
    bool mediaPlaying() const;
    float gain() const;
    unsigned nonzeroSamples() const;
    std::optional<sc_audio_end> wait();
    void reset();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
