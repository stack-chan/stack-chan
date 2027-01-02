#include "stackchan/local_speech_abi.h"
#include "installed_mod.hpp"
#include "chat_audioio_wire.hpp"
#include "dynamixel_host.hpp"
#include "gaze_tracking.hpp"
#include "main_event.hpp"
#include "mod_server_json.hpp"
#include "qr.hpp"
#include "responses_model_host.hpp"
#include "responses_text_host.hpp"
#include "rs30x_pan.hpp"
#include "stackchan/balloon_model.hpp"
#include "stackchan/beacon_abi.h"
#include "stackchan/boot_wifi_abi.h"
#include "stackchan/dnssd_abi.h"
#include "stackchan/drawer_model.hpp"
#include "stackchan/effect_abi.h"
#include "stackchan/hand_pose_abi.h"
#include "stackchan/live_abi.h"
#include "stackchan/localization_abi.h"
#include "stackchan/opus_abi.h"
#include "stackchan/peer_abi.h"
#include "stackchan/preference_abi.h"
#include "stackchan/preference_ble_abi.h"
#include "stackchan/remote_session_abi.h"
#include "stackchan/rfid_abi.h"
#include "stackchan/sd_mods_abi.h"
#include "stackchan/stk_ble_abi.h"
#include "stackchan/temporary_motion_abi.h"
#include "stackchan/units_abi.h"
#include "stackchan/wakeword_abi.h"
#include "stackchan/websocket_abi.h"
#include "stackchan/wifi_setup_abi.h"
#include "stackchan_camera.hpp"
#include "stackchan_inputs.hpp"
#include "stackchan_scs_calibration.hpp"
#include "visual_track.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>
#include <thread>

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

enum class LogLevel : uint8_t { error, warn, info };
template <class... Args>
void hostLog(const ModPlatform& target, LogLevel level, const char* tag, const char* format, Args... args) {
    char line[256];
    const int length = std::snprintf(line, sizeof(line), format, args...);
    if (length <= 0)
        return;
    if (target.log) {
        target.log(static_cast<int>(level), tag, line);
        return;
    }
    std::fprintf(stderr, "%s: %s\n", tag, line);
}

#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
int64_t readUs{}, writeUs{}, transferStartUs{}, koeStartUs{}, koeReadUs{};
uint32_t koeReads{}, koeSamples{};
int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
struct MeasureCall {
    int64_t& total;
    int64_t start = nowUs();
    ~MeasureCall() { total += nowUs() - start; }
};
#endif

sc_status status(voice::Status result) {
    auto* error = std::get_if<voice::Failure>(&result);
    if (!error)
        return SC_OK;
    switch (*error) {
    case voice::Failure::device_busy:
        return SC_BUSY;
    case voice::Failure::resource_exhausted:
        return SC_LIMIT;
    case voice::Failure::unsupported_capability:
        return SC_UNAVAILABLE;
    default:
        return SC_IO;
    }
}

template <class T> bool read(const uint8_t* data, uint32_t size, T& value) {
    if (size != sizeof(value))
        return false;
    std::memcpy(&value, data, sizeof(value));
    return true;
}
} // namespace

host_launcher::Result InstalledMod::runLauncher(host_launcher::Entry entry) {
    using host_launcher::Result;
    if (!platform_.waitInput)
        return Result::error;
    active_ = available_ = true;
    auto result = host_launcher::start(entry, dispatch, this);
    if (platform_.inputReady)
        platform_.inputReady(true);
    while (result == Result::running) {
        uint32_t event{}, session{};
        if (platform_.waitInput(timerDelayMs(), event, session)) {
            if (event == SC_INPUT_CHANGED) {
                if (!ctx_.inputDevices || !ctx_.inputDevices->pending())
                    continue;
            } else if (ui::routeMainEvent(event, session, ctx_.drawer) != ui::MainEvent::deliver)
                continue;
            result = host_launcher::event(event);
        }
        const auto now = std::chrono::steady_clock::now();
        if (result == Result::running && widgetTimer_ && *widgetTimer_ <= now) {
            widgetTimer_.reset();
            if (ctx_.drawer && widgetTimerSession_ == ctx_.drawer->currentMain())
                result = host_launcher::event(SC_WIDGET_TIMEOUT);
        }
        if (result == Result::running && timer_ && *timer_ <= now) {
            timer_.reset();
            result = host_launcher::event(SC_TIMER);
        }
    }
    if (platform_.inputReady)
        platform_.inputReady(false);
    host_launcher::close();
    timer_.reset();
    widgetTimer_.reset();
    if (ctx_.inputDevices)
        ctx_.inputDevices->reset();
    active_ = false;
    return result;
}

bool InstalledMod::recover() {
    if (ownsRuntime_ || !bootGeneration_ || !platform_.waitInput)
        return false;
    ownsRuntime_ = true;
    audioChannels_.beginSession();
    if (ctx_.balloon)
        ctx_.balloon->hide();
    const auto result = runLauncher(stopped_);
    release();
    if (result == host_launcher::Result::error)
        return false;
    if (stopped_ == host_launcher::Entry::manager)
        startup_.resumeAfterManager(activeSlot_, bootGeneration_);
    start();
    if (platform_.inputReady)
        platform_.inputReady(true);
    return true;
}

mod_loader::Installed InstalledMod::start(bool setup) {
    if (setup)
        startup_.setupOnBoot();
    stopped_ = host_launcher::Entry::failure;
    if (available_ || active_)
        close();
    if (ctx_.balloon)
        ctx_.balloon->hide();
    mod_loader::BootReport report;
    auto startCandidate = [](void* opaque, const char* slot, uint32_t generation) -> const char* {
        auto& mod = *static_cast<InstalledMod*>(opaque);
        mod.ownsRuntime_ = true;
        mod.audioChannels_.beginSession();
        if (!++mod.sceneOwner_)
            ++mod.sceneOwner_;
        mod.activeSlot_ = std::string_view(slot) == "mod_b" ? 1U : 0U;
        mod.bootGeneration_ = generation;
        const char* why = mod.startup_.launch(mod.module_, mod.activeSlot_, generation,
                                             [&](auto entry) { return mod.runLauncher(entry); });
        if (!why) {
            mod.available_ = true;
            mod.child_.beginParentEvent();
            if (!mod.module_.event(SC_CONTEXT_CREATED))
                why = mod.module_.error();
            else if (mod.closeRequested_) {
                why = "closed during startup";
                mod.child_.reset();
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
        if (mod.ctx_.drawer)
            mod.ctx_.drawer->finishFaceRecovery();
        if (mod.ctx_.inputDevices)
            mod.ctx_.inputDevices->reservePower(mod.startup_.ownsPower());
        bootRecord(mod.platform_, "mod-boot: ready slot=%s generation=%lu\n", slot,
                   static_cast<unsigned long>(generation));
        return nullptr;
    };
    auto result = mod_loader::openInstalled(module_, dispatch, this, startCandidate, &report);
    startup_.finishSelection();
    if (result != mod_loader::Installed::loaded) {
        activeSlot_ = report.preferredSlot;
        bootGeneration_ = report.generation;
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
    child_.reset();
    if(ctx_.drawer)retainedScene_.close(*ctx_.drawer);
    audioChannels_.beginClose();
    audioChannels_.releaseRaw(discardPlayback);
    audioChannels_.reset();
    speechEnded_.reset();
    sceneNotice_.reset();
    sceneTimer_.reset();
    if (scene_) {
        scene_->release(sceneOwner_);
        scene_.reset();
    }
    ctx_.ui.setHandPose({});
    if (ctx_.drawer) {
        ctx_.drawer->setChatStatus(0, 0);
        ctx_.drawer->timelines.disposeOwner(animation::Owner::mod);
    }
    if (ownsWakeDetector_) {
        if (platform_.wakeCall)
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
    if (platform_.localSpeechCall) platform_.localSpeechCall(SC_LOCAL_SPEECH_CLOSE, nullptr, 0);
    koe_.close();
    mp3_.close();
    frameTimer_.reset();
    guestMiniApp_ = 0;
    disposeRequested_ = false;
    active_ = available_ = closeRequested_ = false;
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
    if (torqueOwned_ || poseOwned_)
        ctx_.motion->detach();
    if (ctx_.servoMaintenance)
        ctx_.servoMaintenance->closeDynamixel();
    poseOwned_ = false;
    if (lightsOwned_)
        ctx_.lighting->lightOff("head");
    pcmScratch_.reset();
    pcmCapacity_ = 0;
    if (lightsTrace_)
        ctx_.lighting->enableTrace(false);
    lightsTrace_ = false;
    torqueOwned_ = lightsOwned_ = directLightsActive_ = false;
    ctx_.ui.reset();
    avatars_ = {};
    if (ctx_.drawer)
        ctx_.drawer->reset();
    if (ctx_.balloon)
        ctx_.balloon->hide();
    module_.close();
}

void InstalledMod::touchEnded(uint32_t event, uint32_t mainSession) {
    if (!active_)
        return;
    if (event == SC_INPUT_CHANGED && ctx_.inputDevices && ctx_.inputDevices->takePowerShortcut()) {
        if (platform_.inputReady)
            platform_.inputReady(false);
        close();
        stopped_ = host_launcher::Entry::manager;
        return;
    }
    if (platform_.usbApprovalTap && platform_.usbApprovalTap(mainSession, event))
        return;
    if (event > SC_FACE_BUTTON_EVENT && event <= SC_FACE_BUTTON_EVENT + 2 * SC_FACE_BUTTON_TOKEN_LIMIT + 1 &&
        (!ctx_.drawer || !ctx_.drawer->ownsFaceButton((event - SC_FACE_BUTTON_EVENT) >> 1)))
        return;
    if (event > SC_DRAWER_SELECTION_BASE && event <= SC_DRAWER_SELECTION_BASE + SC_DRAWER_TOKEN_LIMIT) {
        sc_drawer_selection selection{event - SC_DRAWER_SELECTION_BASE, 0, {}};
        if (!ctx_.drawer || !ctx_.drawer->readDrawerSelection(selection))
            return;
    }
    if (event == SC_INPUT_CHANGED && (!ctx_.inputDevices || !ctx_.inputDevices->pending()))
        return;
    expression::DrawerModel::CanvasCallback canvas;
    if(ctx_.drawer)retainedScene_.sync(*ctx_.drawer);
    const auto main = ui::routeMainEvent(event, mainSession, ctx_.drawer);
    if (main == ui::MainEvent::discard)
        return;
    if (main == ui::MainEvent::unrelated) {
        if (event > SC_MINI_APP_CREATE_BASE && event <= SC_MINI_APP_CREATE_BASE + UINT16_MAX) {
            const auto handle = uint16_t(event - SC_MINI_APP_CREATE_BASE);
            if (!ctx_.drawer || !ctx_.drawer->beginCanvasCallback(handle, canvas))
                return;
            disposeMiniApp();
            guestMiniApp_ = handle;
            callbackCanvas_ = &canvas;
        } else if (event > SC_MINI_APP_DISPOSE_BASE && event <= SC_MINI_APP_DISPOSE_BASE + UINT16_MAX) {
            if (guestMiniApp_ != event - SC_MINI_APP_DISPOSE_BASE)
                return;
            guestMiniApp_ = 0;
            frameTimer_.reset();
        } else if (event >= SC_MINI_APP_TOUCH_BASE && event < SC_MINI_APP_TOUCH_BEGIN_BASE + (320u << 8)) {
            if (!guestMiniApp_ || !ctx_.drawer || !ctx_.drawer->beginCanvasCallback(guestMiniApp_, canvas))
                return;
            callbackCanvas_ = &canvas;
        }
    }
    disposingApp_ = event > SC_MINI_APP_DISPOSE_BASE && event <= SC_MINI_APP_DISPOSE_BASE + UINT16_MAX;
    child_.reconcile(ctx_.drawer ? ctx_.drawer->currentMain() : 0);
    child_.beginParentEvent();
    const bool success = module_.event(event);
    child_.reconcile(ctx_.drawer ? ctx_.drawer->currentMain() : 0);
    disposingApp_ = false;
    callbackCanvas_ = nullptr;
    if (!success) {
        hostLog(platform_, LogLevel::error, "stackchan", "MOD event %lu failed: %s",
                static_cast<unsigned long>(event), module_.error());
        release();
    } else {
        if (disposeRequested_)
            disposeMiniApp();
        if (closeRequested_) {
            close();
            stopped_ = host_launcher::Entry::manager;
        }
    }
}

void InstalledMod::disposeMiniApp() {
    frameTimer_.reset();
    disposeRequested_ = false;
    const auto handle = guestMiniApp_;
    guestMiniApp_ = 0;
    disposingApp_ = true;
    // The callback may already have opened a child on the replacement main.
    child_.reconcile(ctx_.drawer ? ctx_.drawer->currentMain() : 0);
    if (handle && !module_.event(SC_MINI_APP_DISPOSE_BASE + handle))
        hostLog(platform_, LogLevel::error, "stackchan", "MiniApp dispose failed: %s", module_.error());
    disposingApp_ = false;
}

std::optional<uint32_t> InstalledMod::timerDelayMs() const {
    auto next = timer_;
    if (active_ && audioChannels_.pending()) {
        const auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
        if (!next || due < *next)
            next = due;
    }
    if (active_ && platform_.dnsActive && platform_.dnsActive()) {
        const auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        if (!next || due < *next)
            next = due;
    }
    if (active_ && platform_.peerDelayMs) {
        const int delay = platform_.peerDelayMs();
        if (delay >= 0) {
            const auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay);
            if (!next || due < *next)
                next = due;
        }
    }
    if (widgetTimer_ && ctx_.drawer && widgetTimerSession_ == ctx_.drawer->currentMain() &&
        (!next || *widgetTimer_ < *next))
        next = widgetTimer_;
    if (motionTimer_ && (!next || *motionTimer_ < *next))
        next = motionTimer_;
    if (sceneTimer_ && (!next || *sceneTimer_ < *next))
        next = sceneTimer_;
    if (frameTimer_ && (!next || *frameTimer_ < *next))
        next = frameTimer_;
    if (!active_ || !next)
        return {};
    auto delay = std::chrono::ceil<std::chrono::milliseconds>(*next - std::chrono::steady_clock::now());
    return delay.count() <= 0 ? 0u : static_cast<uint32_t>(delay.count());
}

void InstalledMod::scheduleScene() {
    const auto delay = scene_ ? scene_->delay() : -1;
    if (delay < 0)
        sceneTimer_.reset();
    else
        sceneTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay);
}

void InstalledMod::fireScene() {
    using namespace std::chrono;
    if (!active_ || !scene_ || !sceneTimer_ || *sceneTimer_ > steady_clock::now())
        return;
    scene_->tick(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    scheduleScene();
    while (active_ && scene_) {
        sceneNotice_ = scene_->next();
        if (!sceneNotice_)
            break;
        touchEnded(SC_SCENE_EVENT_BASE);
        sceneNotice_.reset();
    }
}

void InstalledMod::fireTimer() {
    if (active_) {
        speechEnded_ = audioChannels_.poll();
        if (speechEnded_) {
            touchEnded(SC_AUDIO_ENDED);
            speechEnded_.reset();
        }
    }
    fireScene();
    if (active_ && platform_.dnsPoll)
        platform_.dnsPoll();
    if (active_ && platform_.peerDelayMs && platform_.peerDelayMs() == 0)
        touchEnded(SC_PEER_READY);
    if (widgetTimer_ && (!ctx_.drawer || widgetTimerSession_ != ctx_.drawer->currentMain()))
        widgetTimer_.reset();
    if (active_ && widgetTimer_ && *widgetTimer_ <= std::chrono::steady_clock::now()) {
        widgetTimer_.reset();
        touchEnded(SC_WIDGET_TIMEOUT, widgetTimerSession_);
    }
    if (active_ && timer_ && *timer_ <= std::chrono::steady_clock::now()) {
        timer_.reset();
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        const auto serial = ++timerSerial_;
        const bool traced = traceDialogue_;
        const unsigned enterStackMin = platform_.stackHighWaterMark ? platform_.stackHighWaterMark() : 0u;
        if (traced)
            hostLog(platform_, LogLevel::info, "mod-calls", "timer=%lu enter stack_min=%u",
                    static_cast<unsigned long>(serial), enterStackMin);
#endif
        touchEnded(SC_TIMER);
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        if (traced || traceDialogue_) {
            const unsigned leaveStackMin = platform_.stackHighWaterMark ? platform_.stackHighWaterMark() : 0u;
            hostLog(platform_, LogLevel::info, "mod-calls",
                    "timer=%lu leave active=%u pending=%u stack_min=%u", static_cast<unsigned long>(serial),
                    unsigned(active_), unsigned(timer_.has_value()), leaveStackMin);
        }
#endif
    }
    if (active_ && motionTimer_ && *motionTimer_ <= std::chrono::steady_clock::now()) {
        motionTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(motionInterval_);
        if (ctx_.ui.snapshot(false).faceMotionEnabled) {
            motionTick_ = true;
            touchEnded(SC_FACE_MOTION_TICK);
            motionTick_ = false;
        }
    }
    if (active_ && frameTimer_ && *frameTimer_ <= std::chrono::steady_clock::now()) {
        frameTimer_.reset();
        if (guestMiniApp_)
            touchEnded(SC_MINI_APP_FRAME_BASE + guestMiniApp_);
    }
}

void InstalledMod::close() {
    if (!ownsRuntime_)
        return;
    closeRequested_ = true;
    child_.reset();
    audioChannels_.beginClose();
    disposeMiniApp();
    const bool closeFailed = active_ && !module_.event(SC_CLOSE);
    if (closeFailed)
        hostLog(platform_, LogLevel::error, "stackchan", "MOD close failed: %s", module_.error());
    release(closeFailed);
}

int32_t InstalledMod::dispatch(void* self, uint32_t op, uint8_t* data, uint32_t size) {
    auto& mod = *static_cast<InstalledMod*>(self);
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    if (op == SC_AUDIO_ACQUIRE)
        mod.sawCapture_ = mod.traceDialogue_ = false;
    if (op == SC_AUDIO_READ)
        mod.sawCapture_ = true;
    if (op == SC_AUDIO_WRITE)
        mod.traceDialogue_ = false;
    if (op == SC_HTTP_OPEN && mod.sawCapture_)
        mod.traceDialogue_ = true;
    const bool traced =
        mod.traceDialogue_ && (op == SC_HTTP_OPEN || op == SC_HTTP_READ || op == SC_HTTP_CLOSE ||
                               op == SC_VOICE_TIMING || op == SC_SCHEDULE);
    if (traced) {
        const unsigned enterStackMin =
            mod.platform_.stackHighWaterMark ? mod.platform_.stackHighWaterMark() : 0u;
        hostLog(mod.platform_, LogLevel::info, "mod-calls", "timer=%lu op=%u enter bytes=%u stack_min=%u",
                static_cast<unsigned long>(mod.timerSerial_), unsigned(op), unsigned(size), enterStackMin);
    }
#endif
    const auto status = mod.call(op, data, size);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    if (op == SC_SCENE_PLAY || op == SC_SCENE_STOP || op == SC_HAND || op == SC_PROP || op == SC_EMOTION ||
        op == SC_TEMPORARY_MOTION) {
        const char* action = op == SC_SCENE_PLAY   ? "play"
                             : op == SC_SCENE_STOP ? "stop"
                             : op == SC_HAND       ? "hand"
                             : op == SC_PROP       ? "prop"
                             : op == SC_EMOTION    ? "face"
                                                   : "neck";
        hostLog(mod.platform_, LogLevel::info, "scene-test", "%s result=%d value=%u", action, int(status),
                unsigned(size && op != SC_HAND && op != SC_PROP ? data[0] : size));
    }
#endif
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    if (status != SC_OK &&
        (op == SC_AUDIO_WRITE || op == SC_AUDIO_READ || op == SC_HTTP_READ || op == SC_HTTP_OPEN))
        hostLog(mod.platform_, LogLevel::warn, "mod-calls", "media op=%u failed status=%d bytes=%u",
                unsigned(op), int(status), unsigned(size));
    if (traced) {
        int32_t detail = 0;
        if (status == SC_OK && op == SC_HTTP_OPEN && size >= sizeof(sc_http_open)) {
            sc_http_open header;
            std::memcpy(&header, data, sizeof(header));
            detail = header.status;
        } else if (status == SC_OK && (op == SC_HTTP_READ || op == SC_SCHEDULE) && size >= sizeof(detail))
            std::memcpy(&detail, data, sizeof(detail));
        const unsigned leaveStackMin =
            mod.platform_.stackHighWaterMark ? mod.platform_.stackHighWaterMark() : 0u;
        hostLog(mod.platform_, LogLevel::info, "mod-calls",
                "timer=%lu op=%u leave status=%d detail=%d stack_min=%u",
                static_cast<unsigned long>(mod.timerSerial_), unsigned(op), int(status), int(detail),
                leaveStackMin);
    }
#endif
    return status;
}

int32_t InstalledMod::transfer(bool record, uint8_t* data, uint32_t size) {
    auto* output = audioChannels_.rawOutput();
    if (!output)
        return SC_UNAVAILABLE;
    if (size <= sizeof(sc_pcm) || (size % 2) || size > 24000 + sizeof(sc_pcm))
        return SC_INVALID;
    sc_pcm header{};
    std::memcpy(&header, data, sizeof(header));
    size_t count = (size - sizeof(header)) / sizeof(int16_t);
    // A guest may place the header or samples at any byte offset.
    if (count > pcmCapacity_) {
        std::unique_ptr<int16_t[]> larger(new (std::nothrow) int16_t[count]);
        if (!larger)
            return SC_LIMIT;
        pcmScratch_ = std::move(larger);
        pcmCapacity_ = count;
    }
    auto* samples = data + sizeof(header);
    auto format = voice::PcmFormat{header.sample_rate, 1};
    if (!record) {
        std::memcpy(pcmScratch_.get(), samples, count * sizeof(int16_t));
        return status(output->write(format, pcmScratch_.get(), count));
    }
    auto result = status(ctx_.audio.microphone.read(format, pcmScratch_.get(), count));
    if (result == SC_OK)
        std::memcpy(samples, pcmScratch_.get(), count * sizeof(int16_t));
    return result;
}

int32_t InstalledMod::call(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_HOST_STARTUP && platform_.waitInput)
        return startup_.call(data, size);
    if (!available_ && !(ownsRuntime_ && op == SC_DYNAMIXEL_REGISTER))
        return SC_UNAVAILABLE;
    if (op==SC_CHILD_OPEN || op==SC_CHILD_FRAME || op==SC_CHILD_CLOSE) {
        if (!ctx_.drawer || closeRequested_ || disposingApp_) return SC_UNAVAILABLE;
        const auto current = ctx_.drawer->currentMain();
        return child_.call(op,data,size,current,
            [](void* context,uint32_t operation,uint8_t* bytes,uint32_t length){
                return static_cast<InstalledMod*>(context)->call(operation,bytes,length);
            },this,ctx_.drawer,retainedScene_.foregroundToken(current));
    }
    const auto text = std::string_view(size ? reinterpret_cast<const char*>(data) : "", size);
    uint32_t value{};
    float gain{};
    auto& audio = ctx_.audio.speaker.runtime;
    if (scene_ && scene_->ownsNeck()) {
        switch (op) {
        case SC_TORQUE:
        case SC_POSE:
        case SC_MOTION_SENSE:
        case SC_TEMPORARY_MOTION:
        case SC_RS30X_PAN_TIMED_ANGLE:
        case SC_DYNAMIXEL_REGISTER:
        case SC_SCS_CALIBRATION:
            return SC_BUSY;
        default:
            break;
        }
    }
    if ((op == SC_LIGHT_ON || op == SC_LIGHT_OFF || op == SC_LIGHT_BLINK || op == SC_LIGHT_RAINBOW) &&
        scene_ && scene_->ownsLight())
        return SC_BUSY;
    if (op == SC_SCENE_START || op == SC_SCENE_START_VISUAL || op == SC_SCENE_PLAY ||
        op == SC_SCENE_ANIMATE) {
        if (closeRequested_ || disposingApp_)
            return SC_BUSY;
        if (!scene_) {
            scene_.reset(new (std::nothrow) InstalledScene(ctx_));
            if (!scene_)
                return SC_LIMIT;
        }
    }
    switch (op) {
    case SC_SCENE_START:
    case SC_SCENE_START_VISUAL: {
        struct sc_scene_start request{};
        std::shared_ptr<VisualTrack> track;
        if (op == SC_SCENE_START_VISUAL) {
            if (size != sizeof(sc_scene_start_visual))
                return SC_INVALID;
            std::memcpy(&request, data, sizeof(request));
            track.reset(new (std::nothrow) VisualTrack);
            if (!track)
                return SC_LIMIT;
            auto& a = track->animation;
            const auto* raw = data + offsetof(sc_scene_start_visual, visual);
            std::memcpy(&a.count, raw + offsetof(sc_scene_visual, count), sizeof(a.count));
            std::memcpy(&a.hands_mask, raw + offsetof(sc_scene_visual, hands_mask), sizeof(a.hands_mask));
            std::memcpy(a.keys, raw + offsetof(sc_scene_visual, keys), sizeof(a.keys));
        } else if (!read(data, size, request))
            return SC_INVALID;
        uint32_t directResources = 0;
        if (directLightsActive_)
            directResources |= SC_SCENE_WIRE_LIGHT;
        if (torqueOwned_ || poseOwned_)
            directResources |= SC_SCENE_WIRE_NECK;
        const auto result = scene_->start(request, sceneOwner_, directResources, std::move(track));
        if (result == SC_OK) {
            std::memcpy(data, &request, sizeof(request));
            scheduleScene();
        }
        return result;
    }
    case SC_SCENE_CLOSE:
        if (!read(data, size, value) || !value)
            return SC_INVALID;
        if (scene_ && scene_->cancel(value, sceneOwner_))
            scheduleScene();
        return SC_OK;
    case SC_SCENE_EVENT_READ:
        if (size != sizeof(sc_scene_notice))
            return SC_INVALID;
        if (!sceneNotice_)
            return SC_UNAVAILABLE;
        std::memcpy(data, &*sceneNotice_, sizeof(*sceneNotice_));
        return SC_OK;
    case SC_PEER_ID:
    case SC_PEER_OPEN:
    case SC_PEER_CLOSE:
    case SC_PEER_DISCOVER:
    case SC_PEER_SEND:
    case SC_PEER_BROADCAST:
    case SC_PEER_NEXT:
        if (platform_.peerCall)
            return platform_.peerCall(op, data, size);
        return SC_PEER_NOT_SUPPORTED;
    case SC_MOTION_SENSE:
        if (size)
            return SC_INVALID;
        if (!ctx_.motion)
            return SC_UNAVAILABLE;
        if (!ctx_.motion->beginPoseSensing())
            return SC_IO;
        torqueOwned_ = true;
        return SC_OK;
    case SC_DNS_CLAIM:
    case SC_DNS_ADVERTISE:
    case SC_DNS_UPDATE:
    case SC_DNS_DISCOVER:
    case SC_DNS_NEXT:
    case SC_DNS_CLOSE:
        if (!platform_.dnsCall)
            return SC_UNAVAILABLE;
        return platform_.dnsCall(op, data, size);
    case SC_LOCALIZE:
        return expression::localizedMessage(data, size);
    case SC_LOCALE_GET:
        if (!ctx_.drawer || size != sizeof(value))
            return SC_INVALID;
        value = unsigned(ctx_.drawer->locale());
        std::memcpy(data, &value, sizeof(value));
        return SC_OK;
    case SC_CHAT_UI: {
        sc_chat_ui state{};
        if (!ctx_.drawer || size != sizeof(state))
            return SC_INVALID;
        std::memcpy(&state, data, sizeof(state));
        if (state.state > SC_CHAT_UI_WAITING || state.input_level > 32768)
            return SC_INVALID;
        ctx_.drawer->setChatStatus(state.state, state.input_level);
        return SC_OK;
    }
    case SC_CHAT_OPENAI_ENCODE:
        return stackchan::chat_audioio::openAIEncode(data, size);
    case SC_CHAT_PCM_LEVEL:
        return chat_audioio::pcmLevel(data, size);
    case SC_CHAT_OPENAI_EVENT:
        return stackchan::chat_audioio::openAIEvent(data, size);
    case SC_WS_CONNECTION_CALL:
    case SC_WS_OPEN:
    case SC_WS_SNAPSHOT:
    case SC_WS_CLOSE:
    case SC_WS_OPEN_MESSAGES:
    case SC_WS_READ_MESSAGE:
    case SC_WS_WORKER_NEXT:
    case SC_WS_WORKER_OPEN:
    case SC_WS_SEND_BINARY:
    case SC_WS_SEND_TEXT:
        if (platform_.websocketCall)
            return platform_.websocketCall(op, data, size);
        return SC_UNAVAILABLE;
    case SC_WAKE_START:
    case SC_WAKE_CHUNK:
    case SC_WAKE_DETECT:
    case SC_WAKE_RESET:
    case SC_WAKE_CLOSE: {
        if (!platform_.wakeCall)
            return SC_UNAVAILABLE;
        if (op != SC_WAKE_START && !ownsWakeDetector_)
            return op == SC_WAKE_CLOSE && size == 0 ? SC_OK : SC_INVALID;
        const auto result = platform_.wakeCall(op, data, size);
        if (op == SC_WAKE_START && result > 0)
            ownsWakeDetector_ = true;
        if (op == SC_WAKE_CLOSE && result == SC_OK)
            ownsWakeDetector_ = false;
        return result;
    }
    case SC_OPUS_OPEN:
    case SC_OPUS_ENCODE:
    case SC_OPUS_DECODE:
    case SC_OPUS_CLOSE:
    case SC_LIVE_OPEN:
    case SC_LIVE_OPEN_SUBSCRIBED:
    case SC_LIVE_CONFIGURED:
    case SC_LIVE_OPEN_PEER:
    case SC_LIVE_OFFER:
    case SC_LIVE_ANSWER:
    case SC_LIVE_RECEIVE:
    case SC_LIVE_SEND:
    case SC_LIVE_READY:
    case SC_LIVE_OPEN_ROUTED:
    case SC_LIVE_DELEGATE:
    case SC_LIVE_NEXT_EVENT:
    case SC_LIVE_STATUS:
    case SC_LIVE_INPUT_LEVEL:
    case SC_LIVE_MUTE:
    case SC_LIVE_CLOSE:
        return platform_.liveCall ? platform_.liveCall(op, data, size) : int32_t(SC_UNAVAILABLE);
    case SC_PREF_BLE_OPEN:
    case SC_PREF_BLE_POLL:
    case SC_PREF_BLE_CLOSE:
        return platform_.preferenceBleCall ? platform_.preferenceBleCall(op, data, size)
                                           : int32_t(SC_UNAVAILABLE);
    case SC_SD_MOD_COUNT:
    case SC_SD_MOD_NAME:
    case SC_SD_MOD_INSTALL:
    case SC_SD_MOD_CLOSE:
        return active_ && platform_.sdModsCall
                   ? platform_.sdModsCall(op, data, size, activeSlot_, bootGeneration_)
                   : int32_t(SC_UNAVAILABLE);
    case SC_STK_BLE_OPEN:
    case SC_STK_BLE_READ:
    case SC_STK_BLE_CLOSE:
        return platform_.stkCall ? platform_.stkCall(op, data, size) : int32_t(SC_UNAVAILABLE);
    case SC_BEACON_ADVERTISE:
    case SC_BEACON_SCAN:
    case SC_BEACON_NEXT:
    case SC_BEACON_CLOSE:
        if (platform_.beaconCall)
            return platform_.beaconCall(op, data, size);
        return SC_UNAVAILABLE;
    case SC_LOCALE_SET:
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        ctx_.drawer->setLocale(expression::normalizeLocale(text));
        return SC_OK;
    case SC_WIFI_OPEN:
    case SC_BOOT_WIFI_OPEN:
    case SC_BOOT_WIFI_READ:
    case SC_BOOT_WIFI_RETRY:
    case SC_BOOT_WIFI_OFFLINE:
    case SC_BOOT_WIFI_CLOSE:
    case SC_WIFI_READ:
    case SC_WIFI_ROW:
    case SC_WIFI_SCAN:
    case SC_WIFI_CANCEL:
    case SC_WIFI_OFFLINE:
    case SC_WIFI_CLOSE:
        return platform_.wifiCall ? platform_.wifiCall(op, data, size, nullptr, 0) : int32_t(SC_UNAVAILABLE);
    case SC_WIFI_CONNECT: {
        if (!platform_.wifiCall)
            return SC_UNAVAILABLE;
        sc_wifi_connect r;
        if (!read(data, size, r) || r.reserved || (bool(r.screen) != bool(r.keyboard)))
            return SC_INVALID;
        char secret[65]{};
        if (r.keyboard && (!ctx_.drawer || !ctx_.drawer->takePassword(r.screen, r.keyboard, secret)))
            return SC_INVALID;
        int result = platform_.wifiCall(op, data, size, secret, std::strlen(secret));
        volatile char* wipe = secret;
        for (unsigned i = 0; i < sizeof(secret); ++i)
            wipe[i] = 0;
        return result;
    }
    case SC_PREF_GET:
    case SC_PREF_SET:
    case SC_PREF_DELETE:
    case SC_PREF_KEYS:
        return platform_.preferenceCall ? platform_.preferenceCall(op, data, size) : int32_t(SC_UNAVAILABLE);
    case SC_CAMERA_AVAILABLE:
        if (size != sizeof(value))
            return SC_INVALID;
        value = ctx_.camera && ctx_.camera->available();
        std::memcpy(data, &value, size);
        return SC_OK;
    case SC_CAMERA_START: {
        sc_camera_options options{};
        if (!read(data, size, options))
            return SC_INVALID;
        return ctx_.camera ? ctx_.camera->start(options) : SC_UNAVAILABLE;
    }
    case SC_CAMERA_CAPTURE: {
        sc_camera_frame frame{};
        if (!read(data, size, frame))
            return SC_INVALID;
        if (!ctx_.camera)
            return SC_UNAVAILABLE;
        const auto result = ctx_.camera->capture(frame);
        if (result == SC_OK)
            std::memcpy(data, &frame, size);
        return result;
    }
    case SC_CAMERA_READ: {
        sc_camera_read block{};
        if (size < sizeof(block) || size > sizeof(block) + 8192)
            return SC_INVALID;
        std::memcpy(&block, data, sizeof(block));
        if (block.length != size - sizeof(block))
            return SC_INVALID;
        if (!ctx_.camera)
            return SC_UNAVAILABLE;
        const auto result = ctx_.camera->read(block, data + sizeof(block));
        if (result == SC_OK)
            std::memcpy(data, &block, sizeof(block));
        return result;
    }
    case SC_CAMERA_RELEASE_FRAME:
        if (!read(data, size, value))
            return SC_INVALID;
        return ctx_.camera ? ctx_.camera->release(value) : SC_UNAVAILABLE;
    case SC_CAMERA_STOP:
        if (size)
            return SC_INVALID;
        return ctx_.camera ? ctx_.camera->stop() : SC_UNAVAILABLE;
    case SC_CAMERA_TEST_PATTERN:
        if (!read(data, size, value) || value > 1)
            return SC_INVALID;
        return ctx_.camera ? ctx_.camera->testPattern(value != 0) : SC_UNAVAILABLE;
    case SC_INPUT_CAPS:
    case SC_INPUT_LISTEN:
    case SC_INPUT_RUN:
    case SC_INPUT_CONFIGURE_PANEL:
    case SC_INPUT_PANEL_SAMPLE:
    case SC_INPUT_NEXT:
    case SC_INPUT_TEST_COUNTS:
    case SC_INPUT_TEST_CAPTURE:
    case SC_INPUT_TEST_DELIVERED:
        return ctx_.inputDevices ? ctx_.inputDevices->call(op, data, size) : SC_UNAVAILABLE;
    case SC_LOCAL_SPEECH_START:
    case SC_LOCAL_SPEECH_READ:
    case SC_LOCAL_SPEECH_CLOSE:
        return platform_.localSpeechCall ? platform_.localSpeechCall(op, data, size) : int32_t(SC_UNAVAILABLE);
    case SC_KOE_READ24:
    case SC_KOE_READ: {
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        MeasureCall measure{koeReadUs};
#endif
        const auto result = op == SC_KOE_READ24 ? koe_.read24(data, size) : koe_.read(data, size);
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        ++koeReads;
        if (result > 0)
            koeSamples += unsigned(result);
#endif
        return result;
    }
    case SC_KOE_TEXT:
    case SC_KOE_START: {
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        MeasureCall measure{koeStartUs};
#endif
        return koe_.start(data, size, op == SC_KOE_TEXT);
    }
    case SC_KOE_CLOSE:
        if (size)
            return SC_INVALID;
        koe_.close();
        return SC_OK;
    case SC_REMOTE_DEACTIVATE:
        if (!platform_.usbCloseDock)
            return SC_UNAVAILABLE;
        if (size)
            return SC_INVALID;
        platform_.usbCloseDock(active_);
        return SC_OK;
    case SC_REMOTE_START:
    case SC_REMOTE_STOP:
    case SC_REMOTE_STATUS:
        return platform_.usbRemoteCall ? platform_.usbRemoteCall(op, data, size) : int32_t(SC_UNAVAILABLE);
    case SC_REMOTE_ACTIVATE:
    case SC_USB_DOCK_START: {
        if (!platform_.usbStartDock)
            return SC_UNAVAILABLE;
        if (size)
            return SC_INVALID;
        auto port = audioChannels_.dockPort();
        if (!port)
            return SC_BUSY;
        return platform_.usbStartDock(std::move(*port), op == SC_REMOTE_ACTIVATE, ctx_.drawer);
    }
    case SC_USB_DOCK_POLL:
        if (!platform_.usbPollDock)
            return SC_UNAVAILABLE;
        if (size)
            return SC_INVALID;
        // The peer starts receiving binary frames after the boot record.
        if (!active_)
            return SC_OK;
        return platform_.usbPollDock();
    case SC_USB_DOCK_CLOSE:
        if (!platform_.usbCloseDock)
            return SC_UNAVAILABLE;
        if (size)
            return SC_INVALID;
        platform_.usbCloseDock(false);
        if (platform_.wifiClose)
            platform_.wifiClose();
        return SC_OK;
    case SC_HAND_PAIR: {
        sc_hand_pair packet{};
        if (!read(data, size, packet))
            return SC_INVALID;
        expression::HandPairState hands{};
        auto decode = [](const sc_hand_pose& p, auto& out) {
            if (p.visible > 1 || p.reserved || p.shape > 4 || p.eighth_turns > 7)
                return false;
            if (p.visible) {
                if (p.x < 0 || p.x >= 320 || p.y < 0 || p.y >= 240)
                    return false;
                out = expression::HandState{
                    static_cast<expression::HandShape>(p.shape), {p.x, p.y}, p.eighth_turns * 0.78539816339f};
            }
            return true;
        };
        if (!decode(packet.left, hands.left) || !decode(packet.right, hands.right))
            return SC_INVALID;
        ctx_.ui.setHandPose(hands);
        return SC_OK;
    }
    case SC_HAND:
        return ctx_.ui.setHandAnimation(text) ? SC_OK : SC_INVALID;
    case SC_PROP:
        return ctx_.ui.playHandProp(text) ? SC_OK : SC_INVALID;
    case SC_EFFECT:
        return ctx_.ui.addEffect(text) ? SC_OK : SC_INVALID;
    case SC_EFFECT_IN_RECT: {
        sc_placed_effect e{};
        if (!read(data, size, e))
            return SC_INVALID;
        const auto* end = static_cast<const char*>(std::memchr(e.name, 0, sizeof(e.name)));
        if (!end || end == e.name)
            return SC_INVALID;
        const auto& b = e.bounds;
        return ctx_.ui.addEffect(std::string_view(e.name, end - e.name), {b.left, b.top, b.width, b.height})
                   ? SC_OK
                   : SC_INVALID;
    }
    case SC_EMOTION:
        if (!read(data, size, value) || value > unsigned(Emotion::hot))
            return SC_INVALID;
        ctx_.ui.setEmotion(Emotion(value));
        return SC_OK;
    case SC_IMAGE_AVATAR_REGISTER:
    case SC_AVDS_REGISTER: {
        if (size <= 40 || size > 40 + (op == SC_AVDS_REGISTER ? 70000u : 256u * 1024))
            return SC_INVALID;
        const auto end = text.substr(0, 40).find('\0');
        if (!end || end == text.npos)
            return SC_INVALID;
        const auto key = text.substr(0, end);
        if (expression::faceDesign(key))
            return SC_INVALID;
        RegisteredAvatar* slot = nullptr;
        for (auto& entry : avatars_) {
            if (entry.avatar && key == entry.name.data())
                return SC_INVALID;
            if (!entry.avatar && !slot)
                slot = &entry;
        }
        if (!slot)
            return SC_LIMIT;
        auto avatar = op == SC_AVDS_REGISTER ? expression::loadAvds(data + 40, size - 40)
                                             : expression::loadImageAvatar(data + 40, size - 40);
        if (!avatar)
            return SC_INVALID;
        std::memcpy(slot->name.data(), data, end + 1);
        slot->avatar = std::move(avatar);
        return SC_OK;
    }
    case SC_AVATAR_UNREGISTER:
        for (auto& entry : avatars_) {
            if (!entry.avatar || text != entry.name.data())
                continue;
            ctx_.ui.unregisterAvatar(entry.avatar);
            entry = {};
            return SC_OK;
        }
        return SC_INVALID;
    case SC_FACE_DESIGN: {
        for (auto& entry : avatars_) {
            if (entry.avatar && text == entry.name.data()) {
                ctx_.ui.setAvatar(entry.avatar);
                return SC_OK;
            }
        }
        const auto design = expression::faceDesign(text);
        if (!design)
            return SC_INVALID;
        ctx_.ui.setFace(*design);
        return SC_OK;
    }
    case SC_FACE_GAZE: {
        sc_gaze gaze;
        if (!read(data, size, gaze) || gaze.eye > 1 || !std::isfinite(gaze.x) || !std::isfinite(gaze.y))
            return SC_INVALID;
        ctx_.ui.setGaze(Eye(gaze.eye), gaze.x, gaze.y);
        return SC_OK;
    }
    case SC_FACE_MOTION_INTERVAL:
        if (!read(data, size, value) || (value && (value < 10 || value > 60000)))
            return SC_INVALID;
        motionInterval_ = value;
        if (value && ctx_.ui.snapshot(false).faceMotionEnabled)
            motionTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(value);
        else
            motionTimer_.reset();
        ctx_.ui.enableCustomMotion(value != 0);
        return SC_OK;
    case SC_FACE_MOTION_READ: {
        if (!motionTick_ || size != sizeof(sc_face_motion_tick))
            return SC_INVALID;
        const auto f = ctx_.ui.snapshot(false);
        sc_face_motion_tick tick{motionInterval_,
                                 {f.leftEye, f.rightEye, f.mouth, 0, f.leftGaze.x, f.leftGaze.y,
                                  f.rightGaze.x, f.rightGaze.y, unsigned(f.emotion), f.primary, f.secondary}};
        std::memcpy(data, &tick, sizeof(tick));
        return SC_OK;
    }
    case SC_FACE_MOTION_APPLY: {
        sc_face_motion_pose p;
        if (!motionTick_ || !read(data, size, p) || p.emotion > unsigned(Emotion::hot))
            return SC_INVALID;
        for (auto n :
             {p.left_open, p.right_open, p.mouth, p.breath, p.left_x, p.left_y, p.right_x, p.right_y})
            if (!std::isfinite(n))
                return SC_INVALID;
        auto ratio = [](float n) { return std::clamp(n, 0.f, 1.f); };
        auto axis = [](float n) { return std::clamp(n, -1.f, 1.f); };
        ctx_.ui.applyMotion({ratio(p.left_open),
                             ratio(p.right_open),
                             ratio(p.mouth),
                             axis(p.breath),
                             {axis(p.left_x), axis(p.left_y)},
                             {axis(p.right_x), axis(p.right_y)},
                             Emotion(p.emotion),
                             p.primary,
                             p.secondary});
        return SC_OK;
    }
    case SC_FACE_MOTION_ENABLED:
        if (size != sizeof(value))
            return SC_INVALID;
        value = ctx_.ui.snapshot(false).faceMotionEnabled;
        std::memcpy(data, &value, sizeof(value));
        return SC_OK;
    case SC_EPOCH_MILLISECONDS: {
        if (size != sizeof(uint64_t))
            return SC_INVALID;
        const auto elapsed = std::chrono::system_clock::now().time_since_epoch();
        const uint64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        std::memcpy(data, &ms, sizeof(ms));
        return SC_OK;
    }
    case SC_FACE_MOTION:
        if (!read(data, size, value) || value > 1)
            return SC_INVALID;
        ctx_.ui.setFaceMotionEnabled(value != 0);
        if (motionInterval_ && value)
            motionTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(motionInterval_);
        else
            motionTimer_.reset();
        return SC_OK;
    case SC_EYE: {
        sc_eye eye;
        if (!read(data, size, eye) || eye.eye > 1 || !std::isfinite(eye.open))
            return SC_INVALID;
        ctx_.ui.setEyeOpen(Eye(eye.eye), eye.open);
        return SC_OK;
    }
    case SC_MOUTH:
        if (!read(data, size, gain) || !std::isfinite(gain))
            return SC_INVALID;
        ctx_.ui.setMouthOpen(gain);
        return SC_OK;
    case SC_COLOR: {
        sc_color color;
        if (!read(data, size, color) || color.theme > 1)
            return SC_INVALID;
        ctx_.ui.setColor(Theme(color.theme), color.r, color.g, color.b);
        return SC_OK;
    }
    case SC_NETWORK:
    case SC_RENDERED_FRAMES:
        if (size != sizeof(value))
            return SC_INVALID;
        value = op == SC_NETWORK ? uint32_t(ctx_.connectivity.network.load()) : ctx_.ui.renderedFrames();
        std::memcpy(data, &value, size);
        return SC_OK;
    case SC_NETWORK_WAIT: {
        if (!read(data, size, value) || value > 60000)
            return SC_INVALID;
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(value);
        while (ctx_.connectivity.network.load() == NetworkState::connecting &&
               std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        value = uint32_t(ctx_.connectivity.network.load());
        std::memcpy(data, &value, size);
        return SC_OK;
    }
    case SC_CRC32:
        if (size < sizeof(value) || size > 8192 + sizeof(value))
            return SC_INVALID;
        std::memcpy(&value, data, sizeof(value));
        if (platform_.crc32) {
            value = platform_.crc32(value, data + sizeof(value), size - sizeof(value));
        } else {
            value = ~value;
            for (uint32_t i = sizeof(value); i < size; ++i) {
                value ^= data[i];
                for (int bit = 0; bit < 8; ++bit)
                    value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
            }
            value = ~value;
        }
        std::memcpy(data, &value, sizeof(value));
        return SC_OK;
    case SC_SAY:
        if (size > SC_AUDIO_SAY_MAX_BYTES)
            return SC_LIMIT;
        return audioChannels_.say(ctx_.conversation.speaker, text,
                                  platform_.selectSpeechRenderer ? platform_.selectSpeechRenderer() : nullptr);
    case SC_AUDIO_LEASE_OPEN:
    case SC_AUDIO_LEASE_CLOSE:
    case SC_AUDIO_LEASE_ABORT:
    case SC_AUDIO_START_SAY:
    case SC_AUDIO_PLAY_SFX:
    case SC_AUDIO_MEDIA_START:
    case SC_AUDIO_MEDIA_STATE:
    case SC_AUDIO_MEDIA_GAIN:
        return audioChannels_.call(op, data, size,
                                   op == SC_AUDIO_START_SAY && platform_.selectSpeechRenderer
                                       ? platform_.selectSpeechRenderer() : nullptr);
    case SC_AUDIO_END_READ:
        if (size != sizeof(sc_audio_end))
            return SC_INVALID;
        if (!speechEnded_)
            return SC_UNAVAILABLE;
        std::memcpy(data, &*speechEnded_, sizeof(sc_audio_end));
        return SC_OK;
    case SC_VOICE_TIMING: {
        if (size != sizeof(sc_voice_timing))
            return SC_INVALID;
        const auto t = audio.timing();
        const sc_voice_timing result{t.nowUs,
                                     t.lastInputUs,
                                     t.firstOutputUs,
                                     t.replyFirstFrameUs,
                                     t.replyLastFrameUs,
                                     t.replyMaxFrameGapUs,
                                     t.replyFrames,
                                     0};
        std::memcpy(data, &result, sizeof(result));
        return SC_OK;
    }
    case SC_AUDIO_STATS: {
        if (size != sizeof(sc_audio_stats))
            return SC_INVALID;
        const auto stats = audio.playbackStats();
        const sc_audio_stats report{stats.submittedFrames, stats.outputFrames, stats.outputSampleRate,
                                    stats.underruns,       stats.longestGapUs, stats.outputLevelQ15,
                                    stats.peakLevelQ15};
        std::memcpy(data, &report, sizeof(report));
        return SC_OK;
    }
    case SC_AUDIO_ACQUIRE: {
        sc_budget budget;
        if (!read(data, size, budget) || !budget.bytes || !budget.milliseconds)
            return SC_INVALID;
        if (budget.bytes > SC_AUDIO_MAX_BUFFER_BYTES)
            return SC_LIMIT;
        auto code = audioChannels_.acquireRaw({budget.milliseconds, budget.bytes});
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        if (code == SC_OK) {
            readUs = writeUs = koeStartUs = koeReadUs = 0;
            koeReads = koeSamples = 0;
            transferStartUs = nowUs();
        }
#endif
        return code;
    }
    case SC_AUDIO_INPUT:
        if (!read(data, size, value) || value > 1)
            return SC_INVALID;
        if (auto* output = audioChannels_.rawOutput())
            return status(output->setInputEnabled(value));
        return SC_UNAVAILABLE;
    case SC_AUDIO_VOLUME:
        if (!read(data, size, gain) || !(gain >= 0 && gain <= 1))
            return SC_INVALID;
        if (auto* output = audioChannels_.rawOutput())
            return status(output->setVolume(gain));
        return SC_UNAVAILABLE;
    case SC_AUDIO_READ:
        return transfer(true, data, size);
    case SC_AUDIO_WRITE: {
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        MeasureCall measure{writeUs};
#endif
        return transfer(false, data, size);
    }
    case SC_AUDIO_PREPARE:
        if (!read(data, size, value) || value < 8000 || value > 48000)
            return SC_INVALID;
        if (auto* output = audioChannels_.rawOutput())
            return status(output->preparePlayback({value, 1}));
        return SC_UNAVAILABLE;
    case SC_AUDIO_DRAIN:
        if (size)
            return SC_INVALID;
        if (auto* output = audioChannels_.rawOutput())
            return status(output->drainPlayback());
        return SC_UNAVAILABLE;
    case SC_AUDIO_ABORT:
    case SC_AUDIO_RELEASE: {
        if (size)
            return SC_INVALID;
        if (!audioChannels_.rawOutput())
            return SC_OK;
        pcmScratch_.reset();
        pcmCapacity_ = 0;
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        auto drainStart = nowUs();
#endif
        auto result = audioChannels_.releaseRaw(op == SC_AUDIO_ABORT);
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        const auto measured = audio.playbackStats();
        hostLog(platform_, LogLevel::info, "voice-render",
                "lease_us=%lld read_us=%lld write_us=%lld drain_us=%lld submitted=%u output=%u peak=%u "
                "underruns=%u koe_start_us=%lld koe_read_us=%lld koe_reads=%u koe_samples=%u",
                static_cast<long long>(nowUs() - transferStartUs), static_cast<long long>(readUs),
                static_cast<long long>(writeUs), static_cast<long long>(nowUs() - drainStart),
                unsigned(measured.submittedFrames), unsigned(measured.outputFrames),
                unsigned(measured.peakLevelQ15), unsigned(measured.underruns),
                static_cast<long long>(koeStartUs), static_cast<long long>(koeReadUs), koeReads, koeSamples);
#endif
        return result;
    }
    case SC_MOTION_LOOK_AT: {
        sc_point point{};
        if (!read(data, size, point) || !std::isfinite(point.x) || !std::isfinite(point.y) ||
            !std::isfinite(point.z))
            return SC_INVALID;
        if (!ctx_.gaze)
            return SC_UNAVAILABLE;
        return ctx_.gaze->lookAt({point.x, point.y, point.z}) ? SC_OK : SC_LIMIT;
    }
    case SC_MOTION_LOOK_AWAY:
        if (size)
            return SC_INVALID;
        if (!ctx_.gaze)
            return SC_UNAVAILABLE;
        ctx_.gaze->lookAway();
        return SC_OK;
    case SC_RS30X_PAN_PRESENT:
    case SC_RS30X_PAN_TIMED_ANGLE:
        return robot_io::rs30xPanCall(ctx_.servoMaintenance, op, data, size);
    case SC_DYNAMIXEL_REGISTER:
        return robot_io::dynamixelCall(ctx_.servoMaintenance, data, size);
    case SC_SCS_CALIBRATION: {
        sc_scs_request request{};
        if (!read(data, size, request))
            return SC_INVALID;
        if (!ctx_.servoMaintenance)
            return SC_UNAVAILABLE;
        double values[4]{};
        const auto result = scsCalibration(*ctx_.servoMaintenance, request, values);
        if (result != SC_OK) {
            if (result == SC_IO)
                hostLog(platform_, LogLevel::warn, "scs-cal", "axis %u operation %u failed",
                        unsigned(request.axis), unsigned(request.action));
            return result;
        }
        if (request.action == SC_SCS_POLL)
            hostLog(platform_, LogLevel::info, "scs-cal", "pan/tilt %.2f %.2f, offsets %.0f %.0f", values[0],
                    values[1], values[2], values[3]);
        request.now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now().time_since_epoch())
                             .count();
        std::memcpy(data, &request, sizeof(request));
        return SC_OK;
    }
    case SC_TEXT_RECEIVE:
        return stackchan::responses::receive(
            data, size, [this](uint8_t* buffer, uint32_t n) { return http_.read(buffer, n); });
    case SC_CHAT_RECEIVE:
        return stackchan::responses::receiveChat(
            data, size, [this](uint8_t* buffer, uint32_t n) { return http_.read(buffer, n); });
    case SC_MODEL_ENCODE:
        return stackchan::responses::encodeModel(data, size);
    case SC_MODEL_DECODE:
        return stackchan::responses::decodeModel(data, size);
    case SC_TEXT_PREPARE:
    case SC_TEXT_FINISH:
        return stackchan::responses::transform(op, data, size);
    case SC_SERVER_JSON_SELECT:
        return modServerJson(data, size);
    case SC_SERVER_ROUTE_RESERVE:
    case SC_SERVER_OPEN:
    case SC_SERVER_NEXT:
    case SC_SERVER_REPLY:
    case SC_SERVER_CLOSE:
    case SC_SERVER_ADDRESS:
        if (platform_.serverCall)
            return platform_.serverCall(server_, op, data, size);
        return SC_UNAVAILABLE;
    case SC_TORQUE:
        if (!read(data, size, value) || value > 1)
            return SC_INVALID;
        if (!ctx_.motion)
            return SC_UNAVAILABLE;
        if (!(ctx_.gaze ? ctx_.gaze->setTorque(value) : ctx_.motion->setTorque(value)))
            return SC_IO;
        torqueOwned_ = value != 0;
        if (!torqueOwned_ && poseOwned_) {
            if (ctx_.motion->sceneUsesSamples())
                ctx_.motion->detach();
            poseOwned_ = false;
        }
        return SC_OK;
    case SC_SCENE_ANIMATE: {
        if (size != sizeof(sc_animation))
            return SC_INVALID;
        auto track = std::shared_ptr<VisualTrack>(new (std::nothrow) VisualTrack);
        if (!track)
            return SC_LIMIT;
        if (!read(data, size, track->animation) || !track->valid())
            return SC_INVALID;
        track->start = VisualTrack::now();
        auto& plan = track->animation.plan;
        auto result = scene_->compatibility(SC_SCENE_PLAY, &plan, sizeof(plan), track->start);
        if (result == SC_OK)
            ctx_.ui.setVisual(std::move(track));
        return result;
    }
    case SC_SCENE_PLAY:
    case SC_SCENE_POLL:
    case SC_SCENE_STOP: {
        if (!scene_) {
            if (op == SC_SCENE_STOP && !size)
                return SC_OK;
            if (op != SC_SCENE_POLL || size != sizeof(sc_cue_batch))
                return SC_INVALID;
            const sc_cue_batch empty{-1, 0, {}};
            std::memcpy(data, &empty, sizeof(empty));
            return SC_OK;
        }
        auto result = scene_->compatibility(op, data, size, VisualTrack::now());
        if (result == SC_OK && op != SC_SCENE_POLL)
            ctx_.ui.setVisual({});
        return result;
    }
    case SC_TEMPORARY_MOTION: {
        sc_temporary_motion cmd{};
        if (!read(data, size, cmd))
            return SC_INVALID;
        if (!ctx_.gaze)
            return SC_UNAVAILABLE;
        if (cmd.operation == 0)
            return ctx_.gaze->beginTemporary() ? SC_OK : SC_BUSY;
        if (cmd.operation == 2)
            return ctx_.gaze->endTemporary() ? SC_OK : SC_IO;
        const auto& p = cmd.pose;
        if (cmd.operation != 1 || !std::isfinite(p.yaw) || !std::isfinite(p.pitch) ||
            !std::isfinite(p.roll) || !std::isfinite(p.seconds) || p.seconds < 0)
            return SC_INVALID;
        return ctx_.gaze->temporaryPose({p.yaw, p.pitch, p.roll}, p.seconds) ? SC_OK : SC_IO;
    }
    case SC_POSE: {
        sc_pose p;
        if (!read(data, size, p))
            return SC_INVALID;
        if (!ctx_.motion)
            return SC_UNAVAILABLE;
        if (ctx_.gaze)
            ctx_.gaze->supersedeTemporary();
        if (!ctx_.motion->setPose({{p.yaw, p.pitch, p.roll}}, p.seconds))
            return SC_IO;
        poseOwned_ = true;
        return SC_OK;
    }
    case SC_BATTERY_LEVEL: {
        if (size != sizeof(uint32_t))
            return SC_INVALID;
        const auto level = ctx_.drawer ? ctx_.drawer->batteryPercent() : -1;
        if (level < 0 || level > 100)
            return SC_UNAVAILABLE;
        const auto percent = uint32_t(level);
        std::memcpy(data, &percent, size);
        return SC_OK;
    }
    case SC_LIGHT_PRESENT:
        if (size != sizeof(value))
            return SC_INVALID;
        value = ctx_.lighting != nullptr;
        std::memcpy(data, &value, size);
        return SC_OK;
    case SC_LIGHT_TRACE:
        if (!read(data, size, value) || value > 1)
            return SC_INVALID;
        if (!ctx_.lighting || !ctx_.lighting->enableTrace(value != 0))
            return SC_UNAVAILABLE;
        lightsTrace_ = value != 0;
        return SC_OK;
    case SC_MOTION_GET_POSE: {
        if (size != sizeof(sc_pose))
            return SC_INVALID;
        if (!ctx_.motion)
            return SC_UNAVAILABLE;
        auto pose = ctx_.motion->getPose();
        if (!pose)
            return SC_IO;
        sc_pose current{float(pose->rotation.y), float(pose->rotation.p), float(pose->rotation.r), 0};
        std::memcpy(data, &current, sizeof(current));
        return SC_OK;
    }
    case SC_LIGHT_ON:
    case SC_LIGHT_OFF:
    case SC_LIGHT_BLINK:
    case SC_LIGHT_RAINBOW: {
        sc_light light{};
        if (!read(data, size, light))
            return SC_INVALID;
        if (!ctx_.lighting)
            return SC_UNAVAILABLE;
        auto& lighting = *ctx_.lighting;
        if (op == SC_LIGHT_OFF) {
            if (!lighting.lightOff("head", light.index, light.count))
                return SC_IO;
            if (light.index <= 0 && light.count >= 12)
                directLightsActive_ = false;
            return SC_OK;
        }
        const bool ok = op == SC_LIGHT_RAINBOW ? lighting.lightRainbow("head", light.index, light.count)
                        : op == SC_LIGHT_BLINK
                            ? lighting.lightBlink("head", light.r, light.g, light.b, light.duration_ms,
                                                  light.index, light.count)
                            : lighting.lightOn("head", light.r, light.g, light.b, light.duration_ms,
                                               light.index, light.count);
        lightsOwned_ = true;
        if (!ok)
            return SC_IO;
        directLightsActive_ = true;
        return SC_OK;
    }
    case SC_MP3_OPEN:
        if (size)
            return SC_INVALID;
        return mp3_.open();
    case SC_MP3_FEED:
        return mp3_.feed(data, size);
    case SC_MP3_CLOSE:
        if (size)
            return SC_INVALID;
        mp3_.close();
        return SC_OK;
    case SC_MP3_PUMP: {
        sc_media_frame frame{};
        auto* output = audioChannels_.mediaOutput();
        if (!output)
            return SC_UNAVAILABLE;
        if (!read(data, size, frame) || frame.discard > 1)
            return SC_INVALID;
        const int16_t* samples{};
        auto code = mp3_.next(frame, samples);
        if (code == SC_OK && samples && !frame.discard)
            code = status(output->write({frame.sample_rate, 1}, samples, frame.frames));
        if (code == SC_OK)
            std::memcpy(data, &frame, sizeof(frame));
        return code;
    }
    case SC_SHT3X_SAMPLE:
        return platform_.sampleTemperature ? platform_.sampleTemperature(data, size)
                                           : int32_t(SC_UNAVAILABLE);
    case SC_RFID_AVAILABLE:
    case SC_RFID_OPEN:
    case SC_RFID_CLOSE:
    case SC_RFID_CARD:
    case SC_RFID_READ_NDEF:
    case SC_RFID_WRITE_TEST_URI:
        if (!platform_.rfidCall)
            return SC_UNAVAILABLE;
        return platform_.rfidCall(op, data, size);
    case SC_ARTWORK_START:
    case SC_ARTWORK_POLL:
    case SC_ARTWORK_ATTACH:
    case SC_ARTWORK_CANCEL:
        return platform_.artworkCall ? platform_.artworkCall(op, data, size, ctx_.drawer)
                                     : int32_t(SC_UNAVAILABLE);
    case SC_HTTP_OPEN:
        return http_.open(data, size);
    case SC_HTTP_REDIRECT_TARGET:
        return http_.redirectTarget(data, size);
    case SC_HTTP_SECONDARY_REDIRECT_TARGET:
        return secondaryHttp_.redirectTarget(data, size);
    case SC_HTTP_SECONDARY_OPEN:
        return secondaryHttp_.open(data, size);
    case SC_HTTP_SECONDARY_READ:
        return secondaryHttp_.read(data, size);
    case SC_HTTP_SECONDARY_CLOSE:
        if (size)
            return SC_INVALID;
        secondaryHttp_.close();
        return SC_OK;
    case SC_HTTP_READ: {
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        MeasureCall measure{readUs};
#endif
        return http_.read(data, size);
    }
    case SC_HTTP_CLOSE:
        if (size)
            return SC_INVALID;
        http_.close();
        return SC_OK;
    case SC_MINI_APP_SPRITE:
    case SC_MINI_APP_CANVAS: {
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        uint16_t handle;
        if (size < sizeof(handle))
            return SC_INVALID;
        std::memcpy(&handle, data, sizeof(handle));
        if (!handle || guestMiniApp_ != handle)
            return SC_INVALID;
        if (callbackCanvas_)
            return ctx_.drawer->updateCallbackCanvas(*callbackCanvas_, op == SC_MINI_APP_SPRITE, data, size)
                       ? SC_OK
                       : SC_INVALID;
        return (op == SC_MINI_APP_CANVAS ? ctx_.drawer->setMiniAppCanvas(data, size)
                                         : ctx_.drawer->setMiniAppSprite(data, size))
                   ? SC_OK
                   : SC_INVALID;
    }
    case SC_MINI_APP_SCHEDULE_FRAME: {
        sc_mini_frame_timer request;
        if (!read(data, size, request) || !guestMiniApp_ || request.handle != guestMiniApp_ ||
            request.delay_ms > 86400000)
            return SC_INVALID;
        if (callbackCanvas_ && !ctx_.drawer->isCurrent(*callbackCanvas_))
            return SC_OK;
        if (!callbackCanvas_ && ctx_.drawer->activeMiniApp() != guestMiniApp_)
            return SC_INVALID;
        if (request.delay_ms)
            frameTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(request.delay_ms);
        else
            frameTimer_.reset();
        return SC_OK;
    }
    case SC_TIMELINE_CREATE: {
        sc_timeline_create r;
        if (!ctx_.drawer || !read(data, size, r))
            return SC_INVALID;
        if (r.scope && ctx_.drawer->currentMain() != r.scope)
            return SC_INVALID;
        r.handle = ctx_.drawer->createModTimeline(r.initial, r.scope);
        if (!r.handle)
            return SC_LIMIT;
        std::memcpy(data, &r, sizeof(r));
        return SC_OK;
    }
    case SC_TIMELINE_PLAY: {
        sc_timeline_plan r{};
        constexpr unsigned header = offsetof(sc_timeline_plan, steps);
        if (!ctx_.drawer || size < header)
            return SC_INVALID;
        std::memcpy(&r, data, header);
        if (!r.count || r.count > SC_TIMELINE_STEPS)
            return SC_INVALID;
        const unsigned bytes = header + r.count * sizeof(sc_timeline_step);
        sc_timeline_starts starts{};
        if (size == bytes + sizeof(starts))
            std::memcpy(&starts, data + bytes, sizeof(starts));
        else if (size != bytes)
            return SC_INVALID;
        std::memcpy(r.steps, data + header, bytes - header);
        return ctx_.drawer->timelines.play(animation::Owner::mod, r.handle, r.steps, r.count, starts)
                   ? SC_OK
                   : SC_INVALID;
    }
    case SC_TIMELINE_SAMPLE: {
        sc_timeline_read r;
        if (!ctx_.drawer || !read(data, size, r) ||
            !ctx_.drawer->timelines.read(animation::Owner::mod, r.handle, r.lane, r.sample))
            return SC_INVALID;
        std::memcpy(data, &r, sizeof(r));
        return SC_OK;
    }
    case SC_TIMELINE_CLOSE: {
        uint32_t handle;
        return ctx_.drawer && read(data, size, handle) &&
                       ctx_.drawer->timelines.dispose(animation::Owner::mod, handle)
                   ? SC_OK
                   : SC_INVALID;
    }
    case SC_TIMELINE_BIND: {
        sc_timeline_binding b;
        return ctx_.drawer && read(data, size, b) && ctx_.drawer->bindAnimation(b) ? SC_OK : SC_INVALID;
    }
    case SC_WIDGET_SLIDER_VALUE: {
        sc_widget n;
        return ctx_.drawer && read(data, size, n) && ctx_.drawer->setWidgetSlider(n) ? SC_OK : SC_INVALID;
    }
    case SC_WIDGET_BUTTON_COLOR: {
        sc_widget_button_color change;
        return ctx_.drawer && read(data, size, change) && ctx_.drawer->setButtonColor(change) ? SC_OK
                                                                                              : SC_INVALID;
    }
    case SC_WIDGET_SCROLL_CHILD_TOP: {
        sc_widget_child_top change;
        return ctx_.drawer && read(data, size, change) && ctx_.drawer->setScrollChildTop(change) ? SC_OK
                                                                                                 : SC_INVALID;
    }
    case SC_WIDGET_CREATE:
    case SC_WIDGET_LABEL: {
        sc_widget item;
        if (!ctx_.drawer || !read(data, size, item))
            return SC_INVALID;
        if (op == SC_WIDGET_LABEL)
            return ctx_.drawer->setWidgetLabel(item) ? SC_OK : SC_INVALID;
        auto status = ctx_.drawer->createWidget(item);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (status == SC_OK && item.kind == SC_WIDGET_SLIDER)
            hostLog(platform_, LogLevel::info, "ui-slider", "mounted value=%u", unsigned(item.color));
#endif
        if (status == SC_OK)
            std::memcpy(data, &item, sizeof(item));
        return status;
    }
    case SC_WIDGET_SCHEDULE: {
        sc_widget_delay delay;
        if (!ctx_.drawer || !read(data, size, delay) || !delay.session ||
            delay.session != ctx_.drawer->currentMain())
            return SC_INVALID;
        widgetTimer_.reset();
        widgetTimerSession_ = delay.session;
        if (delay.ms)
            widgetTimer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay.ms);
        return SC_OK;
    }
    case SC_MAIN_QR:
        return ctx_.drawer ? qr::upload(*ctx_.drawer, data, size) : SC_UNAVAILABLE;
    case SC_MAIN_SCENE3D_COMPOSE:
    case SC_FACE_FRAME_READ:
    case SC_SCENE3D_CAPS:
    case SC_SCENE3D_ROLE_OPEN:
    case SC_SCENE3D_ROLE_CLOSE:
    case SC_SCENE3D_MESH_OPEN:
    case SC_SCENE3D_MESH_WRITE:
    case SC_SCENE3D_MESH_COMMIT:
    case SC_SCENE3D_MESH_CLOSE:
    case SC_MAIN_SCENE3D_POSE:
    case SC_MAIN_SCENE3D_V2:
        if (!ctx_.drawer) return SC_UNAVAILABLE;
        {
            const auto result = retainedScene_.call(*ctx_.drawer, op, data, size, closeRequested_ || disposingApp_);
            if (result == SC_OK && op == SC_SCENE3D_ROLE_CLOSE)
                child_.reconcileLease(retainedScene_.foregroundToken(ctx_.drawer->currentMain()));
            return result;
        }
    case SC_MAIN_SCENE3D:
        if (!ctx_.drawer) return SC_UNAVAILABLE;
        if (size <= sizeof(value)) return SC_INVALID;
        std::memcpy(&value,data,sizeof(value));
        return ctx_.drawer->setMainScene3D(value,data+sizeof(value),size-sizeof(value));
    case SC_MAIN_CURRENT:
    case SC_STARTUP_RESTART:
    case SC_MAIN_CLOSE:
    case SC_MAIN_SHOW_FACE:
    case SC_MAIN_OPEN:
    case SC_MINI_APP_OPEN_WIDGETS:
    case SC_MAIN_TEXT:
    case SC_MAIN_CANVAS:
    case SC_MAIN_SPRITE: {
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        if (op == SC_STARTUP_RESTART) {
            if (!read(data, size, value) || !value || ctx_.drawer->currentMain() != value)
                return SC_INVALID;
            if (!platform_.restart)
                return SC_UNAVAILABLE;
            platform_.restart();
            return SC_OK;
        }
        if (op == SC_MAIN_CURRENT) {
            if (size != sizeof(value))
                return SC_INVALID;
            value = ctx_.drawer->currentMain();
            std::memcpy(data, &value, sizeof(value));
        } else if (op == SC_MAIN_CLOSE) {
            if (!read(data, size, value))
                return SC_INVALID;
            ctx_.drawer->closeMain(value);
            retainedScene_.sync(*ctx_.drawer);
        } else if (op == SC_MAIN_SHOW_FACE) {
            if (size)
                return SC_INVALID;
            if (!disposingApp_)
                ctx_.drawer->exitMiniApp();
            retainedScene_.sync(*ctx_.drawer);
        } else if (op == SC_MAIN_TEXT || op == SC_MAIN_OPEN || op == SC_MINI_APP_OPEN_WIDGETS) {
            sc_mini_app_view view;
            if (!read(data, size, view))
                return SC_INVALID;
            if (op != SC_MAIN_TEXT) {
                const uint16_t app = op == SC_MINI_APP_OPEN_WIDGETS ? guestMiniApp_ : 0;
                if (op == SC_MINI_APP_OPEN_WIDGETS && (!app || app != view.handle))
                    return SC_INVALID;
                if (!ctx_.drawer->setMain(view, app))
                    return SC_INVALID;
                retainedScene_.sync(*ctx_.drawer);
                std::memcpy(data, &view, sizeof(view));
            } else if (!ctx_.drawer->setMainText(view))
                return SC_INVALID;
        } else {
            if (size <= sizeof(value))
                return SC_INVALID;
            std::memcpy(&value, data, sizeof(value));
            if (!ctx_.drawer->setMainCanvas(value, op == SC_MAIN_SPRITE, data + sizeof(value),
                                            size - sizeof(value)))
                return SC_INVALID;
        }
        child_.reconcile(ctx_.drawer->currentMain());
        if (widgetTimer_ && widgetTimerSession_ != ctx_.drawer->currentMain())
            widgetTimer_.reset();
        if (guestMiniApp_ && ctx_.drawer->activeMiniApp() != guestMiniApp_)
            disposeRequested_ = true;
        return SC_OK;
    }
    case SC_MINI_APP_REGISTER:
    case SC_MINI_APP_UNREGISTER:
    case SC_MINI_APP_SET_VIEW:
    case SC_MINI_APP_LAUNCHER:
    case SC_MINI_APP_CLOSE:
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        if (op == SC_MINI_APP_REGISTER)
            return ctx_.drawer->registerMiniApp(data, size) ? SC_OK : SC_INVALID;
        if (op == SC_MINI_APP_SET_VIEW) {
            if (ctx_.drawer->setMiniAppView(data, size)) {
                if (callbackCanvas_)
                    callbackCanvas_->canvas = {};
                return SC_OK;
            }
            uint32_t handle = 0;
            if (size != sizeof(sc_mini_app_view))
                return SC_INVALID;
            std::memcpy(&handle, data, sizeof(handle));
            // A physical Back tap can unmount this view while its callback runs.
            return handle && handle == guestMiniApp_ && ctx_.drawer->activeMiniApp() != handle ? SC_OK
                                                                                               : SC_INVALID;
        }
        if (op == SC_MINI_APP_UNREGISTER) {
            if (!ctx_.drawer->unregisterMiniApp(text))
                return SC_INVALID;
        } else {
            if (size)
                return SC_INVALID;
            if (op == SC_MINI_APP_LAUNCHER)
                ctx_.drawer->openMiniAppLauncher();
            else if (!disposingApp_)
                ctx_.drawer->exitMiniApp();
            retainedScene_.sync(*ctx_.drawer);
        }
        if (guestMiniApp_ && ctx_.drawer->activeMiniApp() != guestMiniApp_)
            disposeRequested_ = true;
        return SC_OK;
    case SC_BALLOON_SHOW:
        if (!ctx_.balloon)
            return SC_UNAVAILABLE;
        return ctx_.balloon->show(data, size) ? SC_OK : SC_INVALID;
    case SC_BALLOON_HIDE:
        if (size)
            return SC_INVALID;
        if (!ctx_.balloon)
            return SC_UNAVAILABLE;
        ctx_.balloon->hide();
        return SC_OK;
    case SC_FACE_BUTTON_ADD: {
        sc_face_button button{};
        if (!ctx_.drawer || !read(data, size, button))
            return SC_INVALID;
        auto status = ctx_.drawer->addFaceButton(button);
        if (status == SC_OK)
            std::memcpy(data, &button, sizeof(button));
        return status;
    }
    case SC_FACE_BUTTON_REMOVE: {
        uint32_t token{};
        if (!ctx_.drawer || !read(data, size, token))
            return SC_INVALID;
        return ctx_.drawer->removeFaceButton(token) ? SC_OK : SC_UNAVAILABLE;
    }
    case SC_DRAWER_ITEM_ADD:
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        return ctx_.drawer->addDrawerItem(data, size);
    case SC_DRAWER_STATE: {
        sc_drawer_toggle state{};
        if (!read(data, size, state))
            return SC_INVALID;
        return ctx_.drawer && ctx_.drawer->setDrawerButtonState(state) ? SC_OK : SC_UNAVAILABLE;
    }
    case SC_DRAWER_SELECTION_READ: {
        sc_drawer_selection selection{};
        if (!read(data, size, selection))
            return SC_INVALID;
        if (!ctx_.drawer || !ctx_.drawer->readDrawerSelection(selection))
            return SC_UNAVAILABLE;
        std::memcpy(data, &selection, sizeof(selection));
        return SC_OK;
    }
    case SC_DRAWER_SET:
    case SC_DRAWER_ADD:
    case SC_DRAWER_REMOVE:
    case SC_DRAWER_OPEN:
    case SC_DRAWER_CLOSE:
        if (!ctx_.drawer)
            return SC_UNAVAILABLE;
        if (op == SC_DRAWER_SET)
            return ctx_.drawer->setDrawerButtons(data, size) ? SC_OK : SC_INVALID;
        if (op == SC_DRAWER_ADD)
            return ctx_.drawer->addDrawerButton(data, size) ? SC_OK : SC_INVALID;
        if (op == SC_DRAWER_REMOVE)
            return ctx_.drawer->removeDrawerButton(text) ? SC_OK : SC_INVALID;
        if (size)
            return SC_INVALID;
        if (op == SC_DRAWER_OPEN)
            ctx_.drawer->openDrawer();
        else
            ctx_.drawer->closeDrawer();
        return SC_OK;
    case SC_FRAME_WINDOW: {
        sc_frame_window window{};
        if (!read(data, size, window))
            return SC_INVALID;
        if (window.command == 1) {
            ctx_.ui.beginFrameWindow();
            return SC_OK;
        }
        if (window.command)
            return SC_INVALID;
        FrameTiming timing;
        if (!ctx_.ui.endFrameWindow(timing))
            return SC_UNAVAILABLE;
        window = {0, timing.frames, timing.elapsedUs, timing.firstUs, timing.lastUs, timing.maxGapUs};
        std::memcpy(data, &window, sizeof(window));
        return SC_OK;
    }
    case SC_SCHEDULE:
        if (!read(data, size, value) || value > 86400000)
            return SC_INVALID;
        if (value)
            timer_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(value);
        else
            timer_.reset();
        return SC_OK;
    case SC_REQUEST_CLOSE:
        if (size)
            return SC_INVALID;
        closeRequested_ = true;
        audioChannels_.beginClose();
        return SC_OK;
    default:
        return SC_UNAVAILABLE;
    }
}
