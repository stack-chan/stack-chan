#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include "wasm3.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
uint32_t operandLimit{};
}
extern "C" IM3Runtime dialogueTestNewRuntime(IM3Environment env, uint32_t bytes, void* user) {
    return m3_NewRuntime(env, operandLimit ? std::min(bytes, operandLimit) : bytes, user);
}

struct Device {
    std::string timeoutPath;
    std::string response, transcript, synthesized;
    uint32_t turns{}, capture{}, offset{}, audible{}, written{}, uploaded{}, reports{}, resets{}, acquires{};
    bool input{}, lease{}, http{}, breakResponse{}, failedReport{}, awaitingMic{};
    uint32_t followupGap{}, recognitionAttempts{}, emptyResponses{}, failedReports{}, maxEmpty{}, responses{};
    uint64_t lastRelease{};
    uint64_t time = 10000000, lastInput{}, firstOutput{};
    bool gameTrial{}, resumeTalk{};
    unsigned spokenTurns = 2;
    unsigned registeredApps{}, gameFrames{};
    bool overlay{}, rightDigitHasTopLeft{};
    int playerY{};
};
template <class T> T load(const uint8_t *p) {
    T v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
template <class T> void put(uint8_t *p, const T &v) { std::memcpy(p, &v, sizeof(v)); }
int32_t dispatch(void *state, uint32_t op, uint8_t *data, uint32_t size) {
    auto &d = *static_cast<Device *>(state);
    switch (op) {
    case SC_MINI_APP_REGISTER:
        ++d.registeredApps;
        return SC_OK;
    case SC_DRAWER_ADD:
    case SC_MINI_APP_SPRITE:
    case SC_MINI_APP_SCHEDULE_FRAME:
        return SC_OK;
    case SC_MINI_APP_CANVAS: {
        const auto header = load<sc_mini_canvas>(data);
        assert(size==sizeof(header) + header.count*sizeof(sc_mini_draw));
        d.overlay = d.rightDigitHasTopLeft = false;
        for (unsigned i=0; i<header.count; ++i) {
            const auto draw = load<sc_mini_draw>(data+sizeof(header)+i*sizeof(sc_mini_draw));
            if (draw.kind == SC_MINI_SPRITE) d.playerY = draw.y;
            else if (draw.width==320 && draw.height==196 && draw.sprite==230) d.overlay=true;
            else if (draw.x<=306 && draw.x+draw.width>306 && draw.y<=12 && draw.y+draw.height>12)
                d.rightDigitHasTopLeft = true;
        }
        ++d.gameFrames;
        return SC_OK;
    }
    case SC_HAND:
    case SC_EMOTION:
    case SC_SCHEDULE:
        if (op == SC_SCHEDULE && d.awaitingMic)
            d.followupGap += load<uint32_t>(data) * 1000;
        return SC_OK;
    case SC_NETWORK_WAIT:
        put(data, 1u);
        return SC_OK;
    case SC_AUDIO_ACQUIRE:
        assert(!d.lease);
        ++d.acquires;
        d.lease = true;
        d.capture = d.written = 0;
        d.firstOutput = 0;
        return SC_OK;
    case SC_AUDIO_INPUT:
        d.input = load<uint32_t>(data);
        return SC_OK;
    case SC_AUDIO_VOLUME:
        return SC_OK;
    case SC_AUDIO_READ: {
        assert(d.lease && d.input);
        auto n = (size - 4) / 2;
        assert(n == 1280);
        ++d.capture;
        d.time += 80000;
        d.lastInput = d.time;
        if (d.awaitingMic) {
            assert(d.followupGap < 100000 && "follow-up capture must start before report/settling");
            d.awaitingMic = false;
        }
        bool speech = d.turns == 0 ? (d.capture == 1 || d.capture == 4 || (d.capture >= 13 && d.capture < 39))
                                   : d.turns < d.spokenTurns && d.capture <= 2;
        if (d.gameTrial) speech = (d.acquires == 2 && d.capture <= 3) ||
                                  (d.resumeTalk && !d.turns && d.capture >= 7 && d.capture < 17);
        if (!d.spokenTurns)
            speech = false;
        for (uint32_t i = 0; i < n; ++i)
            put(data + 4 + 2 * i, int16_t(speech ? (((i / 16) % 2) ? 4800 : -4800) : 0));
        return SC_OK;
    }
    case SC_AUDIO_WRITE: {
        assert(d.lease && !d.input && load<uint32_t>(data) == 16000);
        if (!d.firstOutput)
            d.firstOutput = d.time;
        uint32_t n = size - 4;
        for (uint32_t i = 0; i < n; ++i)
            assert(data[4 + i] == uint8_t((d.written + i) * 31));
        d.written += n;
        d.time += n * 1000000ull / 32000;
        return SC_OK;
    }
    case SC_AUDIO_RELEASE:
        assert(d.lease);
        d.lease = false;
        if (d.written) {
            ++d.turns;
            d.awaitingMic = true;
            d.followupGap = 0;
            d.lastRelease = d.time;
        }
        return SC_OK;
    case SC_AUDIO_STATS: {
        sc_audio_stats a{d.written / 2, d.written / 2, 16000, 0, 0, 0, 1500};
        put(data, a);
        return SC_OK;
    }
    case SC_VOICE_TIMING: {
        sc_voice_timing t{d.time, d.lastInput, d.firstOutput, d.firstOutput, d.time, 40000, 30, 0};
        put(data, t);
        return SC_OK;
    }
    case SC_FRAME_WINDOW: {
        if (!load<uint32_t>(data)) {
            sc_frame_window w{0, 30, 1200000, 20000, 1180000, 40000};
            put(data, w);
        }
        return SC_OK;
    }
    case SC_HTTP_OPEN: {
        assert(!d.http);
        d.http = true;
        auto h = load<sc_http_open>(data);
        std::string url(reinterpret_cast<char *>(data + sizeof h), h.url_size);
        std::string body(reinterpret_cast<char *>(data + size - h.body_size), h.body_size);
        auto path = url.substr(url.rfind('/'));
        if (path == d.timeoutPath) {
            d.http = false;
            return SC_IO;
        }
        d.response.clear();
        d.offset = 0;
        d.time += 120000;
        if (d.awaitingMic)
            d.followupGap += 120000;
        h.status = 200;
        if (path == "/transcribe-reset") {
            ++d.resets;
            d.uploaded = 0;
            h.status = 204;
        } else if (path == "/transcribe-part") {
            assert(body.size() == 60000);
            d.uploaded += body.size();
            h.status = 204;
        } else if (path == "/transcribe") {
            d.uploaded += body.size();
            ++d.recognitionAttempts;
            assert(d.uploaded > 10000);
            d.transcript = d.turns ? "and tomorrow?" : "weather today?";
            d.transcript += std::string(890, 'x');
            d.response = d.transcript;
            if (d.emptyResponses < d.maxEmpty)
                d.response = (++d.emptyResponses % 2) ? "" : " \t\xe3\x80\x80";
            d.uploaded = 0;
        } else if (path == "/respond") {
            ++d.responses;
            assert(body.find(d.transcript) != std::string::npos);
            assert((body.find("sunny") != std::string::npos) == (d.turns >= 1 && d.turns <= 3));
            d.response = d.turns ? "cloudy" : "sunny";
            d.response += std::string(1220, 'z');
            d.synthesized = d.response;
        } else if (path == "/synthesize") {
            assert(body == d.synthesized);
            d.response.resize(41022);
            for (size_t i = 0; i < d.response.size(); ++i)
                d.response[i] = char(i * 31);
        } else if (path == "/dialogue-report") {
            if (load<uint32_t>((const uint8_t *)body.data() + 84) == 0) {
                ++d.failedReports;
                assert(body.size() == 160 && load<uint32_t>((const uint8_t *)body.data() + 84) == 0);
                d.failedReport = true;
                h.status = 204;
                put(data, h);
                return SC_OK;
            }
            assert(load<uint32_t>((const uint8_t *)body.data() + 132) == 41022 && body.size() == 160 &&
                   load<uint32_t>((const uint8_t *)body.data() + 84) == 1);
            assert(load<uint64_t>((const uint8_t *)body.data() + 40) >
                   load<uint64_t>((const uint8_t *)body.data()));
            assert(load<uint64_t>((const uint8_t *)body.data() + 144) == 80000);
            assert(load<uint32_t>((const uint8_t *)body.data() + 156) == 1280);
            ++d.reports;
            h.status = 204;
        } else {
            assert(false);
        }
        put(data, h);
        return SC_OK;
    }
    case SC_HTTP_READ: {
        if (d.breakResponse && d.offset && d.response == d.transcript)
            return SC_IO;
        auto n = std::min<uint32_t>({size - 4, uint32_t(d.response.size() - d.offset), 3201u});
        std::memcpy(data + 4, d.response.data() + d.offset, n);
        d.offset += n;
        put(data, n);
        return SC_OK;
    }
    case SC_HTTP_CLOSE:
        assert(d.http);
        d.http = false;
        return SC_OK;
    default:
        return SC_UNAVAILABLE;
    }
}
static bool verifySilentTimeout(const std::vector<uint8_t>& data) {
    Device idle;
    idle.spokenTurns = 0;
    stackchan::mod_loader::Module mod;
    operandLimit = 1664;
    const bool opened = mod.open(data.data() + 20, data.size() - 20, dispatch, &idle);
    operandLimit = 0;
    assert(opened && mod.event(SC_CONTEXT_CREATED));
    unsigned ticks = 0;
    while ((!idle.acquires || idle.lease) && ++ticks < 410) {
        if (!mod.event(SC_TIMER)) {
            std::cerr << mod.error() << " at silent event " << ticks;
            return false;
        }
    }
    return idle.acquires == 1 && !idle.lease && !idle.turns && idle.capture >= 375 && mod.event(SC_CLOSE);
}
int main(int argc, char **argv) {
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> data{std::istreambuf_iterator<char>(f), {}};
    assert(data.size() > 20 && verifySilentTimeout(data));
    Device d;
    stackchan::mod_loader::Module m;
    assert(data.size() > 20 && m.open(data.data() + 20, data.size() - 20, dispatch, &d));
    assert(m.event(SC_LAUNCH) && m.event(SC_CONTEXT_CREATED));
    unsigned count = 0;
    while (d.reports < 2 && count++ < 1000)
        if (!m.event(SC_TIMER)) {
            std::cerr << m.error() << " at event " << count;
            return 1;
        }
    assert(d.reports == 2 && d.turns == 2 && d.responses == 2 && d.resets == 1 && d.acquires == 3 &&
           !d.lease && m.event(SC_CLOSE));
    Device rotation;
    rotation.spokenTurns = 6;
    stackchan::mod_loader::Module rotated;
    assert(rotated.open(data.data() + 20, data.size() - 20, dispatch, &rotation));
    assert(rotated.event(SC_CONTEXT_CREATED));
    for (unsigned i = 0; i < 2200 && rotation.reports < 6; ++i)
        assert(rotated.event(SC_TIMER));
    assert(rotation.turns == 6 && rotation.reports == 6 && rotated.event(SC_CLOSE));
    for (const std::string fault : {"empty", "disconnect", "/respond", "/synthesize"}) {
        Device interrupted;
        interrupted.breakResponse = fault == "disconnect";
        interrupted.maxEmpty = fault == "empty";
        if (fault.front() == '/') interrupted.timeoutPath = fault;
        stackchan::mod_loader::Module retry;
        assert(retry.open(data.data() + 20, data.size() - 20, dispatch, &interrupted));
        assert(retry.event(SC_CONTEXT_CREATED));
        for (unsigned i = 0; i < 200 && !interrupted.failedReport; ++i)
            assert(retry.event(SC_TIMER));
        interrupted.breakResponse = false;
        interrupted.timeoutPath.clear();
        for (unsigned i = 0; i < 1200 && !interrupted.reports; ++i)
            assert(retry.event(SC_TIMER));
        assert(interrupted.failedReport && interrupted.reports && retry.event(SC_CLOSE));
    }
    Device persistent;
    persistent.maxEmpty = 9;
    stackchan::mod_loader::Module limit;
    assert(limit.open(data.data() + 20, data.size() - 20, dispatch, &persistent));
    assert(limit.event(SC_CONTEXT_CREATED));
    for (unsigned i = 0; i < 600; ++i)
        assert(limit.event(SC_TIMER));
    assert(persistent.recognitionAttempts == 3 && !persistent.lease && persistent.failedReports == 3);
    persistent.maxEmpty = 0;
    assert(limit.event(SC_TOUCH_ENDED));
    for (unsigned i = 0; i < 400 && !persistent.turns; ++i)
        assert(limit.event(SC_TIMER));
    assert(persistent.turns == 1 && limit.event(SC_CLOSE));
    Device mixed;
    mixed.gameTrial = true;
    stackchan::mod_loader::Module game;
    assert(game.open(data.data()+20,data.size()-20,dispatch,&mixed));
    assert(game.event(SC_LAUNCH) && game.event(SC_CONTEXT_CREATED) && mixed.registeredApps==2);
    for (unsigned i=0; i<10; ++i) assert(game.event(SC_TIMER));
    constexpr uint32_t jumpHandle = 0x4a;
    assert(mixed.lease && game.event(SC_MINI_APP_CREATE_BASE+jumpHandle) && !mixed.lease);
    auto frame = [&] { assert(game.event(SC_MINI_APP_FRAME_BASE+jumpHandle)); };
    auto press = [&] { assert(game.event(SC_MINI_APP_TOUCH_BEGIN_BASE + (64 << 8) + 120)); };
    assert(mixed.rightDigitHasTopLeft);
    for (unsigned i=0; i<72; ++i) frame();
    press();
    for (unsigned i=0; i<10; ++i) frame();
    assert(mixed.playerY==91);
    for (unsigned i=0; i<48 && mixed.rightDigitHasTopLeft; ++i) frame();
    assert(!mixed.overlay && !mixed.rightDigitHasTopLeft && mixed.playerY==146);
    for (unsigned i=0; i<140 && !mixed.overlay; ++i) frame();
    assert(mixed.overlay);
    press();
    assert(!mixed.overlay && mixed.rightDigitHasTopLeft && mixed.playerY==146);
    assert(game.event(SC_MINI_APP_DISPOSE_BASE+jumpHandle));
    for (unsigned i=0; i<450; ++i) assert(game.event(SC_TIMER));
    assert(mixed.acquires==2 && !mixed.lease && !mixed.recognitionAttempts);
    assert(game.event(SC_MINI_APP_CREATE_BASE+jumpHandle) && game.event(SC_MINI_APP_DISPOSE_BASE+jumpHandle));
    assert(game.event(SC_TIMER) && mixed.acquires==2);
    mixed.resumeTalk=true;
    assert(game.event(SC_TOUCH_ENDED));
    for (unsigned i=0; i<150 && !mixed.turns; ++i) assert(game.event(SC_TIMER));
    assert(mixed.recognitionAttempts==1 && mixed.turns==1 && game.event(SC_CLOSE));
    std::cout << "Two conversation turns completed in " << count
              << " ticks. Six-turn history rotation and silent microphone release passed.\n";
}
