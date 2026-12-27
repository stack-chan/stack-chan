#pragma once
#include "../../../runtime/audio_channels.hpp"
#include <cstdint>
namespace stackchan::expression {
class DrawerModel;
struct BalloonLayout;
}
namespace stackchan::usb {
enum class MediaStatus : uint8_t;
MediaStatus displayStatus();
int playbackMouthStep();
int32_t startDock(ModAudioChannels::DockPort audio, bool remote, expression::DrawerModel* drawer);
int32_t remoteCall(uint32_t op, uint8_t* data, uint32_t size);
void approvalFrame(uint32_t session, uint32_t revision);
bool isApprovalFrame(uint32_t session, uint32_t revision);
bool approvalTap(uint32_t session, uint32_t event);
int32_t pollDock();
bool taskRunning();
bool captionVisible();
void snapshotCaption(uint64_t& revision, expression::BalloonLayout& layout);
void closeDock(bool finishRequest = false);
int readTouchConsole(char *data, unsigned size);
} // namespace stackchan::usb
