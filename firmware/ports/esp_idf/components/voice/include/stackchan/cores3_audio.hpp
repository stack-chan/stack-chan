#pragma once

#include "stackchan/audio_runtime.hpp"

namespace stackchan::voice {

// Initialize the board before acquiring this shared CoreS3 audio device.
AudioRuntime& coreS3Audio();
Status prepareCoreS3LocalSpeech(AudioRuntime& runtime, PcmFormat format);

uint8_t coreS3DirectPcmGain(float gain);
}
