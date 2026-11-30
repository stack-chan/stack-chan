#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>
namespace stackchan::voice {
class AudioRuntime;
}
namespace stackchan::usb {
int32_t startDock(voice::AudioRuntime &audio);
int32_t remoteCall(voice::AudioRuntime& audio, uint32_t op, uint8_t* data, uint32_t size);
int32_t pollDock();
bool taskRunning();
void closeDock(bool finishRequest = false);
int readTouchConsole(char *data, unsigned size);
} // namespace stackchan::usb
