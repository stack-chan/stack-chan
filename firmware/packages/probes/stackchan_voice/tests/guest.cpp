#include "stackchan/mod_loader.hpp"
#include "stackchan_koe.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
struct Device {
    KoeSynth koe{};
    bool leased{}, timer{};
    uint32_t samples{}, peak{};
};
int32_t call(void* context, uint32_t op, uint8_t* data, uint32_t size) {
    auto& device = *static_cast<Device*>(context);
    switch (op) {
    case SC_KOE_TEXT: return device.koe.start(data, size, true);
    case SC_KOE_READ24: return device.koe.read24(data, size);
    case SC_KOE_READ: return device.koe.read(data, size);
    case SC_KOE_CLOSE: device.koe.close(); return SC_OK;
    case SC_AUDIO_ACQUIRE: assert(!device.leased); device.leased = true; return SC_OK;
    case SC_AUDIO_RELEASE: assert(device.leased); device.leased = false; return SC_OK;
    case SC_SCHEDULE: device.timer = true; return SC_OK;
    case SC_AUDIO_WRITE: {
        assert(device.leased && size > 4 && size <= 4 + 768 * 2 && !(size & 1));
        uint32_t rate;
        std::memcpy(&rate, data, 4);
        assert(rate == 24000);
        for (unsigned i = 4; i < size; i += 2) {
            int16_t value;
            std::memcpy(&value, data + i, 2);
            if (value > int32_t(device.peak)) device.peak = value;
        }
        device.samples += (size - 4) / 2;
        return SC_OK;
    }
    default: return SC_UNAVAILABLE;
    }
}
}
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(file), {}};
    stackchan::mod_loader::Module mod;
    Device device{};
    assert(mod.open(wasm.data(), wasm.size(), call, &device));
    assert(mod.event(SC_LAUNCH) && mod.event(SC_CONTEXT_CREATED));
    uint32_t first{};
    for (int turn = 0; turn < 2; ++turn) {
        device.samples = 0;
        if (!mod.event(SC_TOUCH_ENDED) || !device.timer) { std::fprintf(stderr, "touch: %s\n", mod.error()); return 1; }
        for (int i = 0; device.timer && i < 600; ++i) {
            device.timer = false;
            if (!mod.event(SC_TIMER)) { std::fprintf(stderr, "pump: %s\n", mod.error()); return 1; }
        }
        assert(!device.timer && !device.leased && device.peak > 200 && device.samples > 24000);
        if (turn == 0) first = device.samples;
        else assert(device.samples == first);
    }
    assert(mod.event(SC_CLOSE));
}
