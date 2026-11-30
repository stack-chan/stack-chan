#include "stackchan_mod_installed.hpp"
#include "stackchan/drawer_model.hpp"

#include <cassert>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>
#include <thread>

using namespace stackchan;
namespace {
std::vector<uint8_t> selected;
void select(const char* name) {
    std::ifstream file(name, std::ios::binary);
    assert(file.good());
    selected.assign(std::istreambuf_iterator<char>(file), {});
}

struct AudioDevice final : voice::AudioRuntime {
    size_t leases{}, released{}, reads{}, writes{};
    bool input{}, failRead{};
    size_t sampleBudget{};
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
    voice::Status setVolume(float) override { return voice::success(); }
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
        assert(leases == 1 && !input && count <= sampleBudget && format.channels == 1 && format.sampleRate == 16000);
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

namespace stackchan::mod_loader {
// Flash partition access is the only loader operation replaced in this harness.
Installed openInstalled(Module& mod, Dispatch dispatch, void* user) {
    if (selected.empty()) return Installed::empty;
    auto* contents = static_cast<uint8_t*>(std::malloc(selected.size()));
    assert(contents);
    std::memcpy(contents, selected.data(), selected.size());
    const bool loaded = mod.open(contents, selected.size(), dispatch, user);
    mod.ownedBytes_ = contents;
    return loaded ? Installed::loaded : Installed::invalid;
}
}

int32_t ModHttpStream::open(uint8_t*, uint32_t) { assert(false && "unexpected network access"); return SC_UNAVAILABLE; }
int32_t ModHttpStream::read(uint8_t*, uint32_t) { assert(false && "unexpected network read"); return SC_UNAVAILABLE; }
void ModHttpStream::close() {}

void lightingContracts(InstalledMod&, stackchan::StackchanContext&);

int main(int argc, char** argv) {
    assert(argc >= 3 && argc <= 8);
    ExpressionState scene;
    std::atomic<NetworkState> network{NetworkState::skipped};
    AudioDevice audio;
    StackchanContext context{scene,scene,{{audio},{audio}},{network}};
    expression::DrawerModel drawer;
    BackDuringCallback interrupt(drawer);
    context.motion = &interrupt;
    context.drawer = &drawer;
    InstalledMod mod(context);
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
        selected.clear();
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
