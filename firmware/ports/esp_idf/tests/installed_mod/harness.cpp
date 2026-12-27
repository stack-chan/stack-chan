#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "hand_props.hpp"
#include "installed_mod.hpp"
#include "installed_scene.hpp"
#include "stackchan/balloon_model.hpp"
#include "stackchan/drawer_model.hpp"
#include "visual_track.hpp"

#include <cassert>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>
#include <thread>

using namespace stackchan;
namespace {
constexpr size_t slotBytes = 512 * 1024;
esp_partition_t partitions[2]{{slotBytes}, {slotBytes}};
std::array<std::vector<uint8_t>, 2> flash{std::vector<uint8_t>(slotBytes, 255),
                                          std::vector<uint8_t>(slotBytes, 255)};
void erase(unsigned slot) {
    std::fill(flash[slot].begin(), flash[slot].end(), 255);
}
void select(const char* name, unsigned slot = 0, uint32_t generation = 1) {
    std::ifstream file(name, std::ios::binary);
    assert(file.good());
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(file), {}};
    uint32_t header[]{0x314d4353, uint32_t(wasm.size()), esp_rom_crc32_le(0, wasm.data(), wasm.size()),
                      generation, 0};
    header[4] = esp_rom_crc32_le(0, reinterpret_cast<const uint8_t*>(header), 16);
    assert(wasm.size() + sizeof(header) <= slotBytes);
    erase(slot);
    std::memcpy(flash[slot].data(), header, sizeof(header));
    std::memcpy(flash[slot].data() + sizeof(header), wasm.data(), wasm.size());
}

struct AudioDevice final : voice::AudioRuntime {
    size_t leases{}, released{}, reads{}, writes{}, volumes{}, aborted{};
    bool input{}, failRead{};
    size_t sampleBudget{};
    uint32_t outputRate{16000};
    std::atomic<bool> holdWriting{}, writeStarted{};
    std::vector<int16_t> inputSamples, outputSamples;
    voice::Status acquire(voice::MediaBudget budget, voice::LevelListener) override {
        assert(leases == 0);
        sampleBudget = budget.maxBufferedBytes / sizeof(int16_t);
        ++leases;
        return voice::success();
    }
    voice::Status setInputEnabled(bool enabled) override {
        assert(leases == 1);
        input = enabled;
        return voice::success();
    }
    voice::Status setVolume(float) override {
        ++volumes;
        return voice::success();
    }
    voice::Status abortPlayback() override {
        ++aborted;
        return release();
    }
    voice::Status read(voice::PcmFormat format, int16_t* samples, size_t count) override {
        assert(leases == 1 && input && count <= sampleBudget && format.channels == 1 && format.sampleRate == 16000);
        if (failRead) return voice::Failure::provider_failed;
        ++reads;
        for (size_t i = 0; i < count; ++i) {
            samples[i] = static_cast<int16_t>(inputSamples.size() % 32768 - 16000);
            inputSamples.push_back(samples[i]);
        }
        return voice::success();
    }
    voice::Status write(voice::PcmFormat format, const int16_t* samples, size_t count) override {
        assert(leases == 1 && !input && count <= sampleBudget && format.channels == 1 &&
               format.sampleRate == outputRate);
        writeStarted.store(true);
        while (holdWriting.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ++writes;
        outputSamples.insert(outputSamples.end(), samples, samples + count);
        return voice::success();
    }
    voice::Status release() override { assert(leases == 1); leases = 0; input = false; ++released; return voice::success(); }
};
struct BackDuringCallback final : robot_io::Motion {
    expression::DrawerModel &drawer;
    uint32_t pending{};
    explicit BackDuringCallback(expression::DrawerModel &model) : drawer(model) {}
    bool setTorque(bool on) override {
        if (on) {
            drawer.touchBegin(22, 22);
            pending = drawer.touchEnd(22, 22).event;
        }
        return true;
    }
    bool setPose(robot_io::Pose, double) override { return false; }
    std::optional<robot_io::Pose> getPose() override { return {}; }
};

void expectDefault(const ExpressionState& scene) {
    const auto frame = scene.snapshot();
    assert(frame.emotion == Emotion::neutral && frame.prop.key().empty() && frame.effect.key().empty());
    assert(frame.primary == 0xffff && frame.secondary == 0 && frame.leftEye == 1 && frame.mouth == 0);
}
}

const esp_partition_t* esp_partition_find_first(int, uint8_t sub, const char* name) {
    if (sub == 0x40 && !std::strcmp(name, "mod_a"))
        return &partitions[0];
    if (sub == 0x41 && !std::strcmp(name, "mod_b"))
        return &partitions[1];
    return nullptr;
}
int esp_partition_read(const esp_partition_t* part, size_t offset, void* data, size_t size) {
    if (offset > slotBytes || size > slotBytes - offset)
        return -1;
    std::memcpy(data, flash[part - partitions].data() + offset, size);
    return ESP_OK;
}

int esp_partition_write(const esp_partition_t* part, size_t offset, const void* data, size_t size) {
    if (offset > slotBytes || size > slotBytes - offset)
        return -1;
    std::memcpy(flash[part - partitions].data() + offset, data, size);
    return ESP_OK;
}
int esp_partition_erase_range(const esp_partition_t* part, size_t offset, size_t size) {
    if (offset > slotBytes || size > slotBytes - offset)
        return -1;
    std::memset(flash[part - partitions].data() + offset, 255, size);
    return ESP_OK;
}

int32_t ModHttpStream::open(uint8_t*, uint32_t) { assert(false && "unexpected network access"); return SC_UNAVAILABLE; }
int32_t ModHttpStream::read(uint8_t*, uint32_t) { assert(false && "unexpected network read"); return SC_UNAVAILABLE; }
int32_t ModHttpStream::redirectTarget(uint8_t*, uint32_t) const {
    return SC_UNAVAILABLE;
}
void ModHttpStream::close() {}

void lightingContracts(InstalledMod&, stackchan::StackchanContext&);

int main(int argc, char** argv) {
    if ((argc == 5 || argc == 7) && std::strcmp(argv[1], "--settings-frame") == 0) {
        extern void settingsFrame(const char*, const char*, const char*, int, int);
        settingsFrame(argv[2], argv[3], argv[4], argc == 7 ? std::atoi(argv[5]) : -1,
                      argc == 7 ? std::atoi(argv[6]) : -1);
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--timeline-render") == 0) {
        extern void timelineRenderContract();
        timelineRenderContract();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--widget-render") == 0) {
        extern void widgetRenderContract();
        widgetRenderContract();
        extern void launcherRenderContract();
        launcherRenderContract();
        return 0;
    }
    assert(argc >= 3 && argc <= 8);
    ExpressionState scene;
    std::atomic<NetworkState> network{NetworkState::skipped};
    AudioDevice audio;
    StackchanContext context{scene, {{audio}, {audio}}, {network}};
    expression::DrawerModel drawer;
    BackDuringCallback interrupt(drawer);
    context.motion = &interrupt;
    context.drawer = &drawer;
    if (argc == 3 && std::strcmp(argv[1], "--websocket-lifecycle") == 0) {
        select(argv[2]);
        extern void websocketReleaseContract(StackchanContext&);
        websocketReleaseContract(context);
        return 0;
    }
    static unsigned targetReleases;
    InstalledMod mod(context, {nullptr, [] { ++targetReleases; }});
    if (argc == 3 &&
        (!std::strcmp(argv[1], "--dynamixel-release") || !std::strcmp(argv[1], "--dynamixel-partial"))) {
        select(argv[2]);
        extern void dynamixelRelease(InstalledMod&, StackchanContext&, bool);
        dynamixelRelease(mod, context, !std::strcmp(argv[1], "--dynamixel-partial"));
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--audio-channels") == 0) {
        using namespace std::chrono_literals;
        audio.outputRate = 24000;
        ModPlatform platform{};
        static std::optional<ModAudioChannels::DockPort> dock;
        static unsigned activations, remoteActivations;
        platform.usbStartDock = [](ModAudioChannels::DockPort port, bool remote,
                                   expression::DrawerModel*) -> int32_t {
            assert(!dock && activations < 2 && "dock activated while reserved");
            ++activations;
            if (remote)
                ++remoteActivations;
            dock.emplace(std::move(port));
            return SC_OK;
        };
        platform.usbPollDock = []() -> int32_t {
            assert(dock);
            return dock->begin(false) ? SC_OK : SC_BUSY;
        };
        platform.usbCloseDock = [](bool) {
            assert(dock && dock->finish(false));
            dock.reset();
        };
        static unsigned workers;

        platform.startAudioWorker = [](void (*run)(void*), void* argument) {
            ++workers;
            std::thread(run, argument).detach();
            return true;
        };
        AudioDevice conversation;
        conversation.outputRate = 24000;
        StackchanContext audioContext{.ui = scene,
                                      .audio = {{audio}, {audio}},
                                      .connectivity = {network},
                                      .conversation = {{conversation}},
                                      .drawer = &drawer};
        InstalledMod test(audioContext, platform);
        select(argv[2]);
        assert(test.start() == mod_loader::Installed::loaded);
        auto await = [&](Emotion expected) {
            for (unsigned attempts = 0; attempts < 3000; ++attempts) {
                test.fireTimer();
                if (scene.snapshot().emotion == expected)
                    return;
                assert(test.timerDelayMs());
                std::this_thread::sleep_for(1ms);
            }
            assert(false);
        };

        test.touchEnded();
        assert(scene.snapshot().emotion == Emotion::sleepy && test.timerDelayMs());
        await(Emotion::happy);
        assert(conversation.writes && conversation.released == 2 && !conversation.leases);
        assert(audio.writes && !audio.outputSamples.empty() && !audio.leases && audio.released == 7);
        assert(activations == 2 && remoteActivations == 1 && !dock);

        audio.holdWriting = true;
        audio.writeStarted = false;
        test.touchEnded();
        for (unsigned attempts = 0; attempts < 3000 && !audio.writeStarted.load(); ++attempts)
            std::this_thread::sleep_for(1ms);
        assert(audio.writeStarted.load());
        test.touchEnded();
        audio.holdWriting = false;
        await(Emotion::sad);
        assert(!audio.leases && audio.released == 8 && audio.aborted == 1);

        test.touchEnded();
        test.close();
        assert(!test.timerDelayMs() && !audio.leases && audio.released == 9);
        assert(test.start() == mod_loader::Installed::loaded);
        test.fireTimer();
        assert(scene.snapshot().emotion == Emotion::neutral);
        test.close();
        assert(workers == 3);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--startup-frame") == 0) {
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        extern void startupFrameContract(expression::DrawerModel&);
        startupFrameContract(drawer);
        mod.close();
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--scene-pose") == 0) {
        ModPlatform platform{};
        platform.log = [](int, const char* tag, const char* msg) {
            std::fprintf(stderr, "%s %s\n", tag, msg);
        };
        InstalledMod test(context, platform);
        select(argv[2]);
        assert(test.start() == mod_loader::Installed::loaded);
        auto track = scene.snapshot().visual;
        sc_visual_key pose{};
        assert(track && track->sample(track->start + 800, pose) && pose.hands[0].y == 132);
        test.touchEnded();
        assert(scene.snapshot().visual && scene.snapshot().visual != track);
        test.close();
        assert(!scene.snapshot().visual);
        return 0;
    }
    const bool sceneTap = argc == 3 && std::strcmp(argv[1], "--scene-tap") == 0;
    if (sceneTap || (argc == 3 && std::strcmp(argv[1], "--scene-events") == 0)) {
        extern void sceneMotionContract(StackchanContext&);
        sceneMotionContract(context);
        extern void sceneCallbackContract(StackchanContext&);
        sceneCallbackContract(context);
        struct SceneLights final : robot_io::Lighting {
            uint8_t red{};
            bool lightOn(std::string_view, uint8_t r, uint8_t, uint8_t, uint32_t, int, int) override {
                red = r;
                return true;
            }
            bool lightOff(std::string_view, int, int) override {
                red = 0;
                return true;
            }
            bool lightBlink(std::string_view, uint8_t, uint8_t, uint8_t, uint32_t, int, int) override {
                return false;
            }
            bool lightRainbow(std::string_view, int, int) override { return false; }
        } lights;
        context.lighting = &lights;
        {
            InstalledScene fade(context);
            sc_scene_start request{};
            request.resource_mask = SC_SCENE_WIRE_LIGHT;
            request.duration_ms = 1000;
            request.light_count = 1;
            request.lights[0] = {0,
                                 100,
                                 0,
                                 0.f,
                                 1.f,
                                 1.f,
                                 scene_core::SC_LIGHT_FADE,
                                 scene_core::SC_CURVE_LINEAR,
                                 scene_core::SC_HUE_SHORTEST,
                                 0};
            assert(fade.start(request, 1) == SC_OK);
            const auto t = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
            fade.tick(t + 10);
            assert(fade.delay() > 0 && fade.delay() <= 20);
            fade.tick(t + 150);
            assert(lights.red == 255 && fade.delay() > 700);
            assert(fade.cancel(request.id, 1) && fade.ownsLight());
            fade.tick(t + 151);
            assert(!fade.ownsLight() && !lights.red);
        }
        audio.outputRate = 24000;
        ModPlatform platform{};
        platform.startAudioWorker = [](void (*run)(void*), void* argument) {
            std::thread(run, argument).detach();
            return true;
        };
        platform.log = [](int level, const char*, const char*) { assert(level != 0); };
        InstalledMod test(context, platform);
        expression::BalloonModel balloon;
        context.balloon = &balloon;
        auto text = [&] {
            uint64_t revision{};
            expression::BalloonLayout layout{};
            balloon.snapshot(revision, layout);
            return layout.width && layout.lineCount ? std::string(layout.text.data() + layout.lines[0].begin,
                                                                  layout.lines[0].end - layout.lines[0].begin)
                                                    : std::string{};
        };
        select(argv[2]);
        assert(test.start() == mod_loader::Installed::loaded);
        test.fireTimer();
        if (sceneTap) {
            auto tap = [&] {
                test.touchEnded();
                test.fireTimer();
                assert(scene.snapshot().visual);
            };
            auto advance = [&](int milliseconds) {
                std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
                test.fireTimer();
            };
            assert(!text().empty());
            tap();
            advance(800);
            assert(scene.snapshot().effect.key() == "heart" && scene.snapshot().leftEye < .1f);
            tap();
            assert(scene.snapshot().leftEye == 1 && scene.snapshot().hand.key() == "clap");
            tap();
            assert(scene.snapshot().prop.key() == "read-book" && scene.snapshot().hand.key().empty());
            advance(1550);
            assert(scene.snapshot().prop.key().empty() && scene.snapshot().hand.key() == "thinking");
            assert(scene.snapshot().effect.key() == "idea");
            advance(150);
            assert(audio.released && !audio.leases);
            tap();
            assert(scene.snapshot().prop.key() == "play-guitar" && scene.snapshot().hand.key().empty());
            tap();
            assert(scene.snapshot().prop.key().empty());
            advance(1750);
            assert(!scene.snapshot().visual && text().empty() && !lights.red);
            test.close();
            assert(!test.timerDelayMs() && !audio.leases);
            return 0;
        }
        assert(scene.snapshot().emotion == Emotion::happy && lights.red == 255);
        assert(scene.snapshot().hand.key() == "applause");
        const auto track = scene.snapshot().visual;
        assert(track && !scene.snapshot(false).visual);
        sc_visual_key sample{};
        assert(track->sample(track->start + 400, sample));
        assert(sample.yaw == 0.25f && sample.hands[0].y == 160);
        assert(!track->sample(track->start + 800, sample));
        const auto base = scene.snapshot(false);
        assert(base.emotion == Emotion::neutral && base.hand.key().empty());
        assert(text() == "marker");
        for (unsigned i = 0; i < 500 && text() == "marker"; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            test.fireTimer();
        }
        assert(text() == "speech ended" && !audio.outputSamples.empty());
        std::this_thread::sleep_for(std::chrono::milliseconds(820));
        test.fireTimer(); // Completion starts the next scene from its callback.
        assert(scene.snapshot().emotion == Emotion::neutral && lights.red == 0);
        test.fireTimer();
        assert(scene.snapshot().emotion == Emotion::sad && text() == "next");
        const auto delay = test.timerDelayMs();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        test.touchEnded(); // Closing an ended Scene cannot postpone another Scene.
        assert(delay && test.timerDelayMs() && *test.timerDelayMs() + 5 < *delay);
        test.touchEnded(); // Cancel before the next tick, including its pending marker.
        test.fireTimer();
        assert(scene.snapshot().emotion == Emotion::neutral && text() == "cancelled");
        assert(!scene.snapshot().visual);
        test.touchEnded(); // Starts a scene but closes the module before event delivery.
        test.close();
        test.fireTimer();
        assert(!test.timerDelayMs() && text().empty() && !scene.snapshot().visual);
        assert(test.start() == mod_loader::Installed::loaded);
        test.fireTimer();
        assert(scene.snapshot().emotion == Emotion::happy && text() == "marker");
        test.close();
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--hello-balloon") == 0) {
        expression::BalloonModel balloon;
        expression::BalloonLayout layout{};
        uint64_t revision{};
        context.balloon = &balloon;
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        balloon.snapshot(revision, layout);
        assert(layout.lineCount == 1);
        auto line = layout.lines[0];
        assert(std::string_view(layout.text.data() + line.begin, line.end - line.begin) == "Hello from a MOD!");
        auto initial = revision;
        mod.touchEnded();
        balloon.snapshot(revision, layout);
        assert(revision == initial && !mod.timerDelayMs());
        mod.close();
        balloon.snapshot(revision, layout);
        assert(!layout.width);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--face") == 0) {
        expression::BalloonModel balloon;
        context.balloon = &balloon;
        select(argv[2]);
        extern void verifyFaceGuest(InstalledMod&, ExpressionState&, expression::BalloonModel&);
        verifyFaceGuest(mod, scene, balloon);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--localized-drawer") == 0) {
        select(argv[2]);
        const sc_drawer_button existing{9, "existing", "Existing", ""};
        constexpr std::array<std::string_view, 3> labels{"言語", "Language", "语言"};
        for (unsigned i = 0; i < labels.size(); ++i) {
            const auto locale = static_cast<expression::Locale>(i);
            drawer.setLocale(locale);
            assert(drawer.setDrawerButtons(&existing, sizeof(existing)));
            assert(mod.start() == mod_loader::Installed::loaded);
            const auto state = drawer.snapshot();
            assert(state.count == 2 && std::string_view(state.buttons[0].key) == "existing");
            assert(std::string_view(state.buttons[1].key) == "localized-drawer:language");
            assert(std::string_view(state.buttons[1].label) == labels[i]);
            mod.touchEnded();
            assert(drawer.locale() == locale && drawer.snapshot().appCount == 0);
            assert(drawer.removeDrawerButton(existing.key));
            drawer.openDrawer();
            auto opened = drawer.snapshot();
            opened.drawerEdge = expression::drawerOpenX;
            std::vector<uint16_t> panel(160 * 240);
            expression::drawDrawerOverlay({panel.data(), 160, 240, 160, 160, 0}, opened);
            auto crc = esp_rom_crc32_le(0, reinterpret_cast<const uint8_t*>(panel.data()), panel.size() * 2);
            std::printf("Localized drawer locale=%u rows=%u crc=%08x\n", i, expression::drawerRowCount(opened), crc);
            mod.touchEnded(SC_DRAWER_ACTION_BASE + state.buttons[1].action_id);
            assert(!drawer.snapshot().opened);
            mod.close();
        }
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--hand-props") == 0) {
        select(argv[2]);
        hand_props_test::XsFrames xs(std::getenv("STACKCHAN_HAND_PROP_XS_FRAMES"));
        constexpr std::array<std::string_view, 14> original{
            "sing",           "read-book",     "play-guitar",     "drink-mug",    "play-bongos",
            "scratch-record", "type-keyboard", "pilot-joysticks", "turn-wheel",   "take-photo",
            "whisk-bowl",     "paint-brush",   "water-plant",     "use-magnifier"};
        auto tap = [&] {
            auto before = scene.snapshot();
            assert(!drawer.touchBegin(20, 205).event);
            assert(scene.snapshot().prop.key() == before.prop.key());
            const auto up = drawer.touchEnd(20, 205);
            assert(!up.consumed && !up.event && !up.actionId);
            mod.touchEnded(SC_TOUCH_ENDED);
            assert(drawer.snapshot().appBarVisible);
        };
        for (unsigned load = 0; load < 2; ++load) {
            assert(mod.start() == mod_loader::Installed::loaded);
            for (auto expected : original) {
                auto frame = scene.snapshot();
                assert(frame.prop.key() == expected);
                if (load == 0)
                    xs.verify(frame.prop.key());
                tap();
            }
            assert(scene.snapshot().prop.key() == original.front());
            tap();
            assert(scene.snapshot().prop.key() == original[1]);
            mod.close();
            assert(scene.snapshot().prop.key().empty());
            mod.touchEnded(SC_TOUCH_ENDED);
            assert(scene.snapshot().prop.key().empty());
        }
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--drawer-choices") == 0) {
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        extern void drawerChoicesContract(InstalledMod&, expression::DrawerModel&);
        drawerChoicesContract(mod, drawer);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--timeline-session") == 0) {
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        extern void timelineGuestContract(InstalledMod&, expression::DrawerModel&);
        timelineGuestContract(mod, drawer);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--playground") == 0) {
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        drawer.openMiniAppLauncher();
        drawer.touchBegin(120, 74);
        mod.touchEnded(drawer.touchEnd(120, 74).event);
        auto findCaption = [&](const char* wanted, int timeoutMs = 600) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            while (std::chrono::steady_clock::now() < deadline) {
                mod.fireTimer();
                const auto state = drawer.snapshot();
                expression::WidgetTree tree{};
                if (drawer.copyWidgets(state.mainSession, state.widgetRevision, tree)) {
                    for (unsigned i = 0; i < tree.count; ++i) {
                        sc_widget_box_caption box;
                        std::memcpy(&box, tree.nodes[i].text, sizeof(box));
                        if (std::strcmp(box.caption, wanted) == 0)
                            return tree.nodes[i].id;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            assert(false && "Playground failed to present the requested label");
            return uint16_t{};
        };
        auto tap = [&](const char* caption) {
            const auto id = findCaption(caption);
            mod.touchEnded(SC_WIDGET_TAP_BASE + id, drawer.currentMain());
        };
        tap("Forest");
        findCaption("Forest selected");
        findCaption("Choose a theme color", 2200);
        tap("About");
        findCaption("Choices, overlay, and toast.");
        tap("Exit");
        tap("Close");
        tap("Exit");
        assert(!drawer.activeMiniApp());
        mod.close();
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--widget-sessions") == 0) {
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        auto currentLabel = [&] {
            const auto screen = drawer.snapshot();
            expression::WidgetTree tree{};
            assert(drawer.copyWidgets(screen.mainSession, screen.widgetRevision, tree) && tree.count == 4);
            return std::string(tree.nodes[0].text);
        };
        auto first = drawer.currentMain();
        mod.touchEnded(SC_WIDGET_TAP_BASE + 1, first);
        assert(currentLabel() == "Ready");
        mod.touchEnded(SC_WIDGET_TAP_BASE + 2, first);
        assert(currentLabel() == "Hello!" && mod.timerDelayMs());
        constexpr auto draft = SC_WIDGET_SLIDE_BASE + (3u << 8) + 75;
        constexpr auto release = draft + 128;
        constexpr auto scroll = SC_WIDGET_PIXEL_SCROLL_ZERO - 9;
        mod.touchEnded(draft, first);
        assert(currentLabel() == "Draft");
        mod.touchEnded();
        const auto second = drawer.currentMain();
        assert(second != first && currentLabel() == "Ready" && !mod.timerDelayMs());
        auto discardDrag = [&](uint32_t stale) {
            for (auto event : {uint32_t(scroll), draft, release}) {
                mod.touchEnded(event, stale);
                assert(currentLabel() == "Ready");
            }
        };
        discardDrag(first);
        mod.touchEnded(SC_WIDGET_TAP_BASE + 2, first);
        mod.touchEnded(SC_WIDGET_TIMEOUT, first);
        assert(currentLabel() == "Ready");
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        mod.fireTimer();
        assert(currentLabel() == "Ready");
        mod.touchEnded(scroll, second);
        assert(currentLabel() == "Scroll");
        mod.touchEnded(release, second);
        assert(currentLabel() == "Released");
        mod.touchEnded(SC_WIDGET_TAP_BASE + 2, second);
        assert(currentLabel() == "Hello!");
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        mod.fireTimer();
        assert(currentLabel() == "Elapsed" && !mod.timerDelayMs());
        mod.touchEnded(SC_WIDGET_TAP_BASE + 2, second);
        assert(mod.timerDelayMs());
        assert(mod.start() == mod_loader::Installed::loaded);
        assert(drawer.currentMain() != second && !mod.timerDelayMs());
        discardDrag(second);
        mod.touchEnded(SC_WIDGET_TAP_BASE + 2, second);
        mod.touchEnded(SC_WIDGET_TIMEOUT, second);
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        mod.fireTimer();
        assert(currentLabel() == "Ready");
        mod.close();
        return 0;
    }
    if (argc == 8 && std::strcmp(argv[1], "--boot-slots") == 0) {
        expression::BalloonModel balloon;
        context.balloon = &balloon;
        auto message = [&] {
            uint64_t revision = 0;
            expression::BalloonLayout layout;
            balloon.snapshot(revision, layout);
            return layout.width && layout.lineCount
                       ? std::string(layout.text.data(), layout.lines[layout.lineCount - 1].end)
                       : std::string{};
        };
        auto recovering = [&] { return message().find("USB recovery") != std::string::npos; };
        assert(mod.start() == mod_loader::Installed::empty && recovering());
        mod.close();
        assert(recovering() && targetReleases == 0);
        assert(message().find("A: empty") != std::string::npos &&
               message().find("B: empty") != std::string::npos);
        select(argv[2], 0, 2);
        select(argv[3], 1, 5);
        assert(mod.start() == mod_loader::Installed::loaded && !recovering());
        assert(targetReleases == 1);
        assert(!audio.leases && audio.released == 1 && !mod.timerDelayMs());
        assert(scene.snapshot().prop.key() == "sing");
        mod.touchEnded();
        assert(scene.snapshot().prop.key() == "read-book");
        select(argv[4], 0, 7);
        assert(mod.start() == mod_loader::Installed::invalid && recovering());
        assert(!audio.leases && audio.released == 2 && !mod.timerDelayMs());
        expectDefault(scene);
        assert(audio.volumes == 0 && audio.aborted == 2);
        assert(message().find("MOD event 0 returned") != std::string::npos &&
               message().find("MOD event 3 returned") != std::string::npos);
        select(argv[5], 1, 8);
        assert(mod.start() == mod_loader::Installed::invalid && recovering());
        assert(!audio.leases && audio.released == 3 && !mod.timerDelayMs());
        assert(audio.volumes == 1 && audio.aborted == 3);
        select(argv[6], 1, 9);
        assert(mod.start() == mod_loader::Installed::loaded && audio.leases && mod.timerDelayMs());
        mod.close();
        assert(!audio.leases && !mod.timerDelayMs() && audio.volumes == 2 && audio.aborted == 4);
        select(argv[7], 0, 10);
        flash[1][20] ^= 1;
        assert(mod.start() == mod_loader::Installed::invalid && recovering());
        assert(message().find("A: unsupported MOD ABI") != std::string::npos &&
               message().find("B: payload checksum") != std::string::npos);
        flash[0][16] ^= 1;
        flash[1][0] ^= 1;
        assert(mod.start() == mod_loader::Installed::invalid && recovering());
        assert(message().find("A: header checksum") != std::string::npos &&
               message().find("B: invalid package header") != std::string::npos);
        select(argv[2], 1, 11);
        assert(mod.start() == mod_loader::Installed::loaded && !recovering());
        assert(scene.snapshot().prop.key() == "sing");
        mod.close();
        context.balloon = nullptr;
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--lighting-check") == 0) {
        select(argv[2]);
        lightingContracts(mod, context);
        return 0;
    }
    assert(mod.start() == mod_loader::Installed::empty);
    if (argc==5 && std::strcmp(argv[1],"--avatars")==0) {
        for (int i=2;i<=3;++i) {
            select(argv[i]);
            assert(mod.start()==mod_loader::Installed::loaded);
            auto retained=scene.snapshot().avatar;
            assert(retained);
            for (int tap=0;tap<3;++tap) mod.touchEnded();
            if (i==2) assert(!scene.snapshot().avatar);
            mod.close();
            assert(!scene.snapshot().avatar && retained->prepare(Emotion::happy,1,1,1,{}, {},0));
        }
        select(argv[4]);
        assert(mod.start()==mod_loader::Installed::loaded);
        for (int i=0;i<24;++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(35));
            mod.fireTimer();
            auto f=scene.snapshot(), desired=scene.snapshot(false);
            assert(f.customMotion && f.mouth>0 && desired.mouth==0 && f.leftGaze.x==f.rightGaze.x);
            assert(f.leftEye==(f.leftGaze.x>0 ? .125f : 1.f));
        }
        mod.touchEnded();
        assert(!mod.timerDelayMs() && scene.snapshot().mouth==0);
        mod.touchEnded();
        assert(mod.timerDelayMs());
        mod.close();
        assert(!mod.timerDelayMs() && !scene.snapshot().customMotion);
        return 0;
    }
    if (argc==3 && std::strcmp(argv[1],"--main-screen")==0) {
        select(argv[2]);
        assert(mod.start()==mod_loader::Installed::loaded);
        auto tap=[&](int x,int y) {
            auto begin=drawer.touchBegin(x,y);
            if (begin.event) mod.touchEnded(begin.event,begin.mainSession);
            auto end=drawer.touchEnd(x,y);
            if (end.event) mod.touchEnded(end.event,end.mainSession);
            else if (end.actionId) mod.touchEnded(SC_DRAWER_ACTION_BASE+end.actionId);
            else if (!end.consumed) mod.touchEnded(SC_TOUCH_ENDED);
        };
        mod.touchEnded();
        const auto first=drawer.currentMain();
        assert(first && std::strstr(drawer.snapshot().view.text,"Ready"));
        tap(150,110);
        assert(std::strstr(drawer.snapshot().view.text,"Hello!") && mod.timerDelayMs());
        tap(250,20);
        assert(drawer.snapshot().screen==expression::ScreenKind::launcher && !mod.timerDelayMs());
        tap(100,73);
        assert(drawer.activeMiniApp()==1);
        tap(100,120);
        const auto second=drawer.currentMain();
        assert(second && first!=second && std::strstr(drawer.snapshot().view.text,"Ready"));
        mod.touchEnded(SC_MAIN_TOUCH_BASE+(20<<8)+35,first);
        drawer.closeMain(first);
        assert(drawer.currentMain()==second);
        tap(30,120);
        assert(drawer.snapshot().screen==expression::ScreenKind::face);
        tap(300,22);
        tap(235,22);
        assert(drawer.currentMain() && !drawer.snapshot().opened);
        mod.close();
        assert(!drawer.currentMain() && !mod.timerDelayMs());
        return 0;
    }
    for (size_t run = 0; run < 2; ++run) {
        select(argv[1]);
        assert(mod.start() == mod_loader::Installed::loaded);
        assert(scene.snapshot().prop.key() == "sing");
        mod.touchEnded();
        assert(scene.snapshot().prop.key() == "read-book");
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        expectDefault(scene);
        erase(0);
        assert(mod.start() == mod_loader::Installed::empty);
        const size_t idle = audio.released;
        mod.touchEnded();
        assert(audio.released == idle);
        mod.close();
        expectDefault(scene);
        select(argv[2]);
        assert(mod.start() == mod_loader::Installed::loaded);
        expectDefault(scene);
        const auto before = audio.reads;
        mod.touchEnded();
        assert(audio.reads > before && audio.writes == audio.reads && audio.inputSamples == audio.outputSamples);
        assert(audio.leases == 0 && !audio.input && scene.snapshot().emotion == Emotion::neutral);
        audio.failRead = true;
        const auto releases = audio.released;
        mod.touchEnded();
        assert(audio.leases == 0 && audio.released == releases + 1);
        assert(scene.snapshot().emotion == Emotion::sad);
        audio.failRead = false;
        const auto attempts = audio.released;
        mod.touchEnded();
        assert(audio.released == attempts + 1);
        mod.close();
    }
    if (argc>=4) {
        select(argv[3]);
        assert(mod.start()==mod_loader::Installed::loaded);
        const auto open=drawer.snapshot();
        assert(open.opened && open.count==2);
        drawer.touchBegin(190,54);
        const auto selectSettings=drawer.touchEnd(190,54);
        assert(selectSettings.consumed && selectSettings.actionId==3);
        mod.touchEnded(SC_DRAWER_ACTION_BASE+selectSettings.actionId);
        assert(scene.snapshot().emotion==Emotion::happy && !drawer.snapshot().opened);
        mod.close();
        assert(drawer.snapshot().count==0);
    }
    if (argc >= 5) {
        select(argv[4]);
        assert(mod.start() == mod_loader::Installed::loaded);
        assert(drawer.snapshot().appCount == 2);
        auto tap = [&](int x, int y) {
            drawer.touchBegin(x, y);
            const auto hit = drawer.touchEnd(x, y);
            if (hit.event) mod.touchEnded(hit.event);
        };
        tap(100, 120);
        tap(254, 22);
        tap(120, 74);
        assert(drawer.activeMiniApp() == 1);
        assert(std::strstr(drawer.snapshot().view.text, "C++ MiniApp"));
        tap(120, 118);
        assert(std::strcmp(drawer.snapshot().view.text, "Taps: 1") == 0);
        tap(22, 22);
        assert(drawer.activeMiniApp() == 0);
        mod.touchEnded(SC_MINI_APP_CREATE_BASE + 1);
        mod.touchEnded(SC_MINI_APP_TOUCH_BASE + (120u << 8) + 74);
        tap(254, 22);
        tap(120, 118);
        assert(drawer.activeMiniApp() == 0);
        assert(scene.snapshot().emotion == Emotion::happy);
        tap(254, 22);
        tap(120, 74);
        assert(drawer.activeMiniApp() == 1);
        mod.close();
        assert(drawer.snapshot().appCount == 0);
    }
    if (argc >= 6) {
        select(argv[5]);
        assert(mod.start() == mod_loader::Installed::loaded);
        drawer.openMiniAppLauncher();
        drawer.touchBegin(120, 74);
        mod.touchEnded(drawer.touchEnd(120, 74).event);
        assert(drawer.activeMiniApp() == 7);
        const auto pressed = drawer.touchBegin(12, 52);
        assert(pressed.event == SC_MINI_APP_TOUCH_BEGIN_BASE + (12 << 8) + 8);
        mod.touchEnded(pressed.event);
        assert(scene.snapshot().emotion == Emotion::angry);
        mod.touchEnded(drawer.touchEnd(12, 52).event);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        mod.fireTimer();
        assert(scene.snapshot().emotion == Emotion::happy && scene.snapshot().mouth == 1);
        assert(mod.timerDelayMs().has_value());
        for (int y = 0; y < 196; ++y) {
            for (int x = 0; x < 320; ++x) {
                if ((x == 12 && y == 8) || (x == 20 && y == 16)) continue;
                const auto coordinate = float(y * 320 + x + 1) / 65536;
                mod.touchEnded(drawer.touchBegin(x, 44 + y).event);
                assert(scene.snapshot().leftEye == coordinate);
                mod.touchEnded(drawer.touchEnd(x, 44 + y).event);
                assert(scene.snapshot().rightEye == coordinate);
            }
        }
        mod.touchEnded(drawer.touchBegin(20, 60).event);
        assert(interrupt.pending == SC_MINI_APP_DISPOSE_BASE + 7);
        assert(drawer.snapshot().appCount == 1 && !drawer.snapshot().canvas.visible());
        assert(!mod.timerDelayMs());
        mod.touchEnded(interrupt.pending);
        assert(drawer.activeMiniApp() == 0 && !mod.timerDelayMs());
        mod.close();
    }
    for (int package = 6; package < argc; ++package) {
        const bool combined = package == 7;
        if (combined) network = NetworkState::connected;
        select(argv[package]);
        assert(mod.start() == mod_loader::Installed::loaded);
        auto runUntilCapture = [&]() {
            const auto before = audio.reads;
            for (int tick = 0; tick < 12 && audio.reads == before; ++tick) {
                const auto delay = mod.timerDelayMs();
                assert(delay);
                std::this_thread::sleep_for(std::chrono::milliseconds(*delay));
                mod.fireTimer();
            }
            assert(audio.reads > before && audio.input);
        };
        if (combined) runUntilCapture();
        drawer.openMiniAppLauncher();
        auto launcher = drawer.snapshot();
        unsigned row = 0;
        while (row < launcher.appCount && std::strcmp(launcher.apps[row].id, "sample.stackchan-jump")) ++row;
        assert(row < launcher.appCount);
        const int y = 74 + 44 * int(row);
        drawer.touchBegin(120, y);
        mod.touchEnded(drawer.touchEnd(120, y).event);
        auto pixels = [&]() {
            std::vector<uint16_t> result(320 * 196);
            auto view = drawer.snapshot();
            assert(view.canvas.visible());
            view.canvas.draw({result.data(), 320, 196, 320, 0, 44});
            return result;
        };
        const auto initial = pixels();
        mod.touchEnded(drawer.touchBegin(125, 80).event);
        mod.touchEnded(drawer.touchEnd(125, 80).event);
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        mod.fireTimer();
        assert(pixels() != initial && mod.timerDelayMs().has_value());
        for (unsigned frame = 0; frame < 150 && mod.timerDelayMs(); ++frame) {
            std::this_thread::sleep_for(std::chrono::milliseconds(*mod.timerDelayMs()));
            mod.fireTimer();
        }
        assert(!mod.timerDelayMs() && pixels() != initial);
        mod.touchEnded(drawer.touchBegin(319, 239).event);
        mod.touchEnded(drawer.touchEnd(319, 239).event);
        assert(pixels() == initial && mod.timerDelayMs().has_value());
        auto active = drawer.activeMiniApp();
        drawer.touchBegin(22, 22);
        mod.touchEnded(drawer.touchEnd(22, 22).event);
        mod.touchEnded(SC_MINI_APP_FRAME_BASE + active);
        assert(drawer.snapshot().appCount == launcher.appCount && !drawer.snapshot().canvas.visible());
        if (combined) runUntilCapture();
        mod.close();
        assert(!drawer.snapshot().canvas.visible() && !mod.timerDelayMs());
    }
}
