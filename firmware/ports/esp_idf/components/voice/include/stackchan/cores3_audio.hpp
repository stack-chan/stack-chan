#pragma once

#include "stackchan/audio_runtime.hpp"

namespace stackchan::voice {

// Initialize M5Unified before acquiring this shared CoreS3 audio device.
AudioRuntime& coreS3Audio();

uint8_t coreS3DirectPcmGain(float gain);
}
