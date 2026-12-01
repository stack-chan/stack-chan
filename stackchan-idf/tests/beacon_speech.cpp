#include "../components/voice/playback_meter.hpp"
#include "../components/voice/tests/test_ports.hpp"
#include "stackchan/beacon_abi.h"
#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/speech.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using namespace stackchan;

namespace {
enum class Path : std::uint8_t { reject, noOutput, render };

struct Probe : voice::test::Runtime {
    sc_beacon packet{};
    Path path{};
    bool delivered{}, requested{};
    voice::PlaybackMeter meter;

    voice::Status acquire(voice::MediaBudget budget, voice::LevelListener notify) override {
        if (path == Path::reject)
            return voice::Failure::device_busy;
        meter.arm(0);
        return Runtime::acquire(budget, notify);
    }

    voice::Status write(voice::PcmFormat format, const int16_t* pcm, size_t count) override {
        assert(leases == 1);
        meter.submitted(count);
        if (path == Path::render)
            meter.feed(pcm, count, format.channels, format.sampleRate, 0);
        return voice::success();
    }

    static int32_t call(void* user, uint32_t op, uint8_t* data, uint32_t size) {
        auto& p = *static_cast<Probe*>(user);
        switch (op) {
        case SC_BEACON_NEXT:
            if (p.delivered)
                return SC_BUSY;
            assert(size == sizeof(p.packet));
            std::memcpy(data, &p.packet, size);
            p.delivered = true;
            return SC_OK;
        case SC_SAY: {
            assert(p.delivered && !p.requested);
            p.requested = true;
            p.meter.begin();
            const auto result = speech::say({p}, {reinterpret_cast<char*>(data), size});
            const auto stats = p.meter.get(0);
            const bool accepted = std::holds_alternative<std::monostate>(result);
            assert(p.leases == 0 && accepted == (p.path != Path::reject));
            assert((stats.submittedFrames > 0) == accepted);
            assert((stats.peakLevelQ15 > 0) == (p.path == Path::render));
            assert(stats.outputFrames == (p.path == Path::render ? stats.submittedFrames : 0));
            std::printf("major=%u minor=%u say=%s submitted=%u output=%u peak=%u\n", unsigned(p.packet.major),
                        unsigned(p.packet.minor), accepted ? "ok" : "busy", stats.submittedFrames,
                        stats.outputFrames, stats.peakLevelQ15);
            if (!accepted)
                assert(std::get<voice::Failure>(result) == voice::Failure::device_busy);
            return accepted ? SC_OK : SC_BUSY;
        }
        case SC_BEACON_SCAN:
        case SC_BEACON_CLOSE:
        case SC_SCHEDULE:
            return SC_OK;
        default:
            return SC_INVALID;
        }
    }
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    assert(bytes.size() > 20);
    uint16_t major = 0;
    for (auto path : {Path::reject, Path::noOutput, Path::render}) {
        Probe probe;
        probe.path = path;
        probe.packet.major = ++major;
        probe.packet.minor = major == 2 ? 2 : 1;
        mod_loader::Module scanner;
        assert(scanner.open(bytes.data() + 20, bytes.size() - 20, Probe::call, &probe));
        assert(scanner.event(SC_CONTEXT_CREATED));
        const bool ok = scanner.event(SC_TIMER);
        assert(ok == (path != Path::reject));
        assert(probe.requested);
    }
}
