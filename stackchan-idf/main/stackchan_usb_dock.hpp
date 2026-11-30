#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>
namespace stackchan::voice {
class AudioRuntime;
}
namespace stackchan::usb {
int32_t startDock(voice::AudioRuntime &audio);
int32_t pollDock();
void closeDock();
int readTouchConsole(char *data, unsigned size);
} // namespace stackchan::usb
