#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>
namespace stackchan::voice {
class AudioRuntime;
}
namespace stackchan::expression {
class DrawerModel;
}
namespace stackchan::usb {
int32_t startDock(voice::AudioRuntime &audio);
int32_t remoteCall(voice::AudioRuntime& audio, expression::DrawerModel* drawer, uint32_t op, uint8_t* data, uint32_t size);
void approvalFrame(uint32_t session, uint32_t revision);
bool isApprovalFrame(uint32_t session, uint32_t revision);
bool approvalTap(uint32_t session, uint32_t event);
int32_t pollDock();
bool taskRunning();
void closeDock(bool finishRequest = false);
int readTouchConsole(char *data, unsigned size);
} // namespace stackchan::usb
