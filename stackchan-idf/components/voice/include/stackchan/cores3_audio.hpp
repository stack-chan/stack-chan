#pragma once

#include "stackchan/voice.hpp"

namespace stackchan::voice {

// Initialize M5Unified before acquiring this shared CoreS3 audio device.
AudioRuntime& coreS3Audio();

}
