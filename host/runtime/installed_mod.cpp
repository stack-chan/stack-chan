#include "installed_mod.hpp"
#include "../../stackchan-idf/sdk/include/stackchan/wakeword_abi.h"
#include "gaze_tracking.hpp"
#include "stackchan/balloon_model.hpp"
#include "stackchan_camera.hpp"
#include "stackchan_inputs.hpp"
#include <cstdio>
#include <string_view>

using namespace stackchan;
namespace {
// Ready, reject and recovery are installer records even when a MOD silences the ESP logger.
template <class... Args> void bootRecord(const ModPlatform& target, const char* format, Args... args) {
    char line[256];
    const int length = std::snprintf(line, sizeof(line), format, args...);
    if (length <= 0 || size_t(length) >= sizeof(line))
        return;
    if (target.writeBoot) {
        target.writeBoot(line, static_cast<size_t>(length));
        return;
    }
    std::fputs(line, stdout);
    std::fflush(stdout);
}
} // namespace

mod_loader::Installed InstalledMod::start() {
    if (available_ || active_)
        close();
    if (ctx_.balloon)
        ctx_.balloon->hide();
    mod_loader::BootReport report;
    auto startCandidate = [](void* opaque, const char* slot, uint32_t generation) -> const char* {
        auto& mod = *static_cast<InstalledMod*>(opaque);
        mod.ownsRuntime_ = true;
        const char* why = nullptr;
        if (!mod.module_.event(SC_LAUNCH))
            why = mod.module_.error();
        else {
            mod.available_ = true;
            if (!mod.module_.event(SC_CONTEXT_CREATED))
                why = mod.module_.error();
            else if (mod.closeRequested_) {
                why = "closed during startup";
                if (!mod.module_.event(SC_CLOSE))
                    bootRecord(mod.platform_, "mod-boot: close failed: %s\n", mod.module_.error());
            }
        }
        if (why) {
            bootRecord(mod.platform_, "mod-boot: reject slot=%s generation=%lu: %s\n", slot,
                       static_cast<unsigned long>(generation), why);
            mod.release(true);
            return why;
        }
        mod.active_ = true;
        mod.activeSlot_ = std::string_view(slot) == "mod_b" ? 1U : 0U;
        mod.bootGeneration_ = generation;
        bootRecord(mod.platform_, "mod-boot: ready slot=%s generation=%lu\n", slot,
                   static_cast<unsigned long>(generation));
        return nullptr;
    };
    auto result = mod_loader::openInstalled(module_, dispatch, this, startCandidate, &report);
    if (result != mod_loader::Installed::loaded) {
        bootRecord(platform_, "mod-boot: recovery A=%s B=%s\n", report.reason[0].data(),
                   report.reason[1].data());
        if (ctx_.balloon) {
            struct {
                sc_balloon_header header;
                char text[192];
            } packet{};
            packet.header.options = {SC_BALLOON_AUTO, SC_BALLOON_AUTO, SC_BALLOON_AUTO,      SC_BALLOON_AUTO,
                                     SC_BALLOON_AUTO, SC_BALLOON_AUTO, SC_BALLOON_AUTO_TAIL, 0};
            const int length =
                std::snprintf(packet.text, sizeof(packet.text), "USB recovery: install a MOD\nA: %s\nB: %s",
                              report.reason[0].data(), report.reason[1].data());
            if (length > 0 && unsigned(length) < sizeof(packet.text))
                ctx_.balloon->show(&packet, sizeof(packet.header) + length);
        }
    }
    return result;
}
void InstalledMod::release(bool discardPlayback) {
    if (!ownsRuntime_)
        return;
    ownsRuntime_ = false;
    ctx_.ui.setHandPose({});
    if (ctx_.drawer) {
        ctx_.drawer->setChatStatus(0, 0);
        ctx_.drawer->timelines.disposeOwner(animation::Owner::mod);
    }
    if (ownsWakeDetector_) {
        platform_.wakeCall(SC_WAKE_CLOSE, nullptr, 0);
        ownsWakeDetector_ = false;
    }
    if (platform_.release)
        platform_.release();
    widgetTimer_.reset();
    widgetTimerSession_ = 0;
    motionTimer_.reset();
    motionInterval_ = 0;
    motionTick_ = false;
    koe_.close();
    mp3_.close();
    frameTimer_.reset();
    guestMiniApp_ = 0;
    disposeRequested_ = false;
    active_ = available_ = closeRequested_ = false;
    bootGeneration_ = 0;
    timer_.reset();
    http_.close();
    secondaryHttp_.close();
    if (platform_.closeServer)
        platform_.closeServer(server_);
    if (ctx_.gaze)
        ctx_.gaze->reset();
    if (ctx_.camera)
        ctx_.camera->stop();
    if (ctx_.inputDevices)
        ctx_.inputDevices->reset();
    if (audioOwned_) {
        auto& audio = ctx_.audio.speaker.runtime;
        if (discardPlayback)
            audio.abortPlayback();
        else
            audio.release();
    }
    if (torqueOwned_ || poseOwned_)
        ctx_.motion->detach();
    if (ctx_.motion)
        ctx_.motion->closeDynamixel();
    poseOwned_ = false;
    if (lightsOwned_)
        ctx_.lighting->lightOff("head");
    pcmScratch_.reset();
    pcmCapacity_ = 0;
    if (lightsTrace_)
        ctx_.lighting->enableTrace(false);
    lightsTrace_ = false;
    audioOwned_ = torqueOwned_ = lightsOwned_ = false;
    ctx_.ui.reset();
    avatars_ = {};
    if (ctx_.drawer)
        ctx_.drawer->reset();
    if (ctx_.balloon)
        ctx_.balloon->hide();
    module_.close();
}
