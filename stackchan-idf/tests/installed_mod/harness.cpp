#include "stackchan_mod_installed.hpp"
#include "stackchan/drawer_model.hpp"

#include <cassert>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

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

int main(int argc, char** argv) {
    assert(argc >= 3 && argc <= 5);
    ExpressionState scene;
    std::atomic<NetworkState> network{NetworkState::skipped};
    AudioDevice audio;
    StackchanContext context{scene,scene,{{audio},{audio}},{network}};
    expression::DrawerModel drawer;
    context.drawer = &drawer;
    InstalledMod mod(context);
    assert(mod.start() == mod_loader::Installed::empty);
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
    if (argc == 5) {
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
}
