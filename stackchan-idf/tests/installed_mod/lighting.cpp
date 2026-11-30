#include "stackchan_mod_installed.hpp"
#include <cassert>
#include <cstring>
#include <thread>
#include <vector>

namespace {
using namespace stackchan;
struct Lights final : robot_io::Lighting {
    std::vector<uint32_t> commands;
    bool tracing{};
    bool enableTrace(bool enabled) override { tracing = enabled; return true; }
    bool lightOn(std::string_view name, uint8_t r, uint8_t g, uint8_t b, uint32_t ms, int i, int n) override {
        assert(name == "head" && !r && g == 64 && !b && ms == 100 && i == 2 && n == 3);
        commands.push_back(SC_LIGHT_ON);
        return true;
    }
    bool lightOff(std::string_view name, int i, int n) override {
        assert(name == "head" && i == 0 && n == 12);
        commands.push_back(SC_LIGHT_OFF);
        return true;
    }
    bool lightBlink(std::string_view name, uint8_t r, uint8_t g, uint8_t b, uint32_t ms, int i, int n) override {
        assert(name == "head" && !r && !g && b == 64 && ms == 300 && i == 2 && n == 3);
        commands.push_back(SC_LIGHT_BLINK);
        return true;
    }
    bool lightRainbow(std::string_view name, int i, int n) override {
        assert(name == "head" && i == 2 && n == 3);
        commands.push_back(SC_LIGHT_RAINBOW);
        return true;
    }
};
}

void lightingContracts(InstalledMod& mod, stackchan::StackchanContext& ctx) {
    Lights lights;
    ctx.lighting = &lights;
    for (int level : {72,-1}) {
        assert(mod.start() == stackchan::mod_loader::Installed::loaded);
        ctx.drawer->setStatus(12, 0, level);
        ctx.drawer->openMiniAppLauncher();
        ctx.drawer->touchBegin(120,74);
        mod.touchEnded(ctx.drawer->touchEnd(120,74).event);
        lights.commands.clear();
        for (unsigned stage = 0; stage < 4; ++stage) {
            const auto delay = mod.timerDelayMs();
            assert(delay);
            std::this_thread::sleep_for(std::chrono::milliseconds(*delay+1));
            mod.fireTimer();
        }
        assert(lights.tracing);
        const std::vector<uint32_t> expected{SC_LIGHT_ON, SC_LIGHT_BLINK, SC_LIGHT_RAINBOW, SC_LIGHT_OFF};
        assert(lights.commands == expected);
        auto snapshot = ctx.drawer->snapshot();
        assert(std::strcmp(snapshot.view.text, level == 72 ? "Head LEDs OK, battery 072%" :
                           "Head LEDs OK, battery unavailable") == 0);
        mod.close();
        assert(!lights.tracing && lights.commands.size() > expected.size() && lights.commands.back() == SC_LIGHT_OFF);
    }
    ctx.lighting = nullptr;
}
