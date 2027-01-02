#pragma once
#include "audio_channels.hpp"
#include "child_module.hpp"
#include "scene3d_runtime.hpp"
#include "installed_scene.hpp"
#include "host_startup.hpp"
#include "stackchan/context.hpp"
#include "stackchan/drawer_model.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan_koe.hpp"
#include "stackchan_mod_http.hpp"
#include "stackchan_mod_server.hpp"
#include "stackchan_mp3.hpp"
#include <chrono>
#include <memory>

struct ModPlatform {
    void (*writeBoot)(const char*, size_t){};
    void (*release)(){};
    int32_t (*artworkCall)(uint32_t, uint8_t*, uint32_t, stackchan::expression::DrawerModel*){};
    int32_t (*peerCall)(uint32_t, uint8_t*, uint32_t){};
    int (*peerDelayMs)(){};
    int32_t (*dnsCall)(uint32_t, uint8_t*, uint32_t){};
    bool (*dnsActive)(){};
    void (*dnsPoll)(){};
    int32_t (*beaconCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*rfidCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*serverCall)(ModServer&, uint32_t, uint8_t*, uint32_t){};
    void (*closeServer)(ModServer&){};
    int32_t (*websocketCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*stkCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*liveCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*wakeCall)(uint32_t, const uint8_t*, uint32_t){};
    int32_t (*preferenceBleCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*sdModsCall)(uint32_t, uint8_t*, uint32_t, unsigned, uint32_t){};
    void (*restart)(){};
    int32_t (*wifiCall)(uint32_t, uint8_t*, uint32_t, const char*, size_t){};
    void (*wifiClose)(){};
    int32_t (*preferenceCall)(uint32_t, uint8_t*, uint32_t){};
    bool (*usbApprovalTap)(uint32_t, uint32_t){};
    void (*usbCloseDock)(bool){};
    int32_t (*usbRemoteCall)(uint32_t, uint8_t*, uint32_t){};
    int32_t (*usbStartDock)(ModAudioChannels::DockPort, bool remote, stackchan::expression::DrawerModel*){};
    int32_t (*usbPollDock)(){};
    int32_t (*sampleTemperature)(void*, uint32_t){};
    void (*log)(int, const char*, const char*){};
    unsigned (*stackHighWaterMark)(){};
    void* (*allocDecoder)(size_t){};
    void (*freeDecoder)(void*){};
    uint32_t (*crc32)(uint32_t, const uint8_t*, uint32_t){};
    ModAudioChannels::StartWorker startAudioWorker{};
    bool (*waitInput)(std::optional<uint32_t>, uint32_t&, uint32_t&){};
    void (*inputReady)(bool){};
    int32_t (*localSpeechCall)(uint32_t, uint8_t*, uint32_t){};
    ModAudioChannels::RenderSpeech (*selectSpeechRenderer)(){};
};
class InstalledMod {
  public:
    explicit InstalledMod(stackchan::StackchanContext& context, ModPlatform platform = {})
        : ctx_(context), platform_(platform),
          audioChannels_(context.audio.speaker.runtime, stackchan::speech::render, platform.startAudioWorker),
          mp3_(platform.allocDecoder, platform.freeDecoder) {}
    ~InstalledMod() { close(); }
    stackchan::mod_loader::Installed start(bool setup = false);
    bool recover();
    bool running() const { return active_; }
    void touchEnded(uint32_t event = SC_TOUCH_ENDED, uint32_t mainSession = 0);
    void close();
    std::optional<uint32_t> timerDelayMs() const;
    void fireTimer();

  private:
    static int32_t dispatch(void*, uint32_t, uint8_t*, uint32_t);
    int32_t call(uint32_t op, uint8_t* data, uint32_t size);
    int32_t transfer(bool record, uint8_t* data, uint32_t size);
    void release(bool discardPlayback = false);
    void disposeMiniApp();
    stackchan::StackchanContext& ctx_;
    ModPlatform platform_;
    host_launcher::Startup startup_;
    host_launcher::Entry stopped_{host_launcher::Entry::failure};
    host_launcher::Result runLauncher(host_launcher::Entry);
    bool ownsRuntime_{};
    unsigned activeSlot_{};
    uint32_t bootGeneration_{};
    bool ownsWakeDetector_{};
    stackchan::mod_loader::Module module_;
    stackchan::child::Module child_;
    stackchan::scene3d::RetainedRuntime retainedScene_;
    struct RegisteredAvatar {
        std::array<char, 40> name{};
        std::shared_ptr<stackchan::expression::Avatar> avatar;
    };
    std::array<RegisteredAvatar, 4> avatars_{};
    ModHttpStream http_;
    ModHttpStream secondaryHttp_;
    ModServer server_;
    std::unique_ptr<int16_t[]> pcmScratch_;
    size_t pcmCapacity_{};
    ModAudioChannels audioChannels_;
    std::optional<sc_audio_end> speechEnded_;
    KoeSynth koe_;
    ModMp3 mp3_;
    std::optional<std::chrono::steady_clock::time_point> timer_;
    std::optional<std::chrono::steady_clock::time_point> frameTimer_;
    uint16_t guestMiniApp_{};
    uint32_t widgetTimerSession_{};
    std::optional<std::chrono::steady_clock::time_point> widgetTimer_;
    uint32_t motionInterval_{};
    std::optional<std::chrono::steady_clock::time_point> motionTimer_;
    std::optional<std::chrono::steady_clock::time_point> sceneTimer_;
    std::unique_ptr<InstalledScene> scene_;
    std::optional<sc_scene_notice> sceneNotice_;
    uint32_t sceneOwner_{};
    void scheduleScene();
    void fireScene();
    bool motionTick_{};
    stackchan::expression::DrawerModel::CanvasCallback* callbackCanvas_{};
    bool disposeRequested_{}, disposingApp_{};
    bool available_{}, active_{}, closeRequested_{}, torqueOwned_{}, poseOwned_{}, lightsOwned_{},
        directLightsActive_{}, lightsTrace_{};
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    bool sawCapture_{}, traceDialogue_{};
    uint32_t timerSerial_{};
#endif
};
